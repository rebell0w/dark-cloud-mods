// DCCK: optional ray tracing for shader packs (only when g.ray_query; renderer.cpp turns it on).
//
// Each frame the scene a pack sees (ExecutePackPoint's solid draws) becomes one bottom-level acceleration
// structure with a geometry per draw, each moved into the pack's world (camera-relative blocks) by its own
// transform, clip_to_world * mvp; a top-level structure holds that one instance. Packs trace it with
// GL_EXT_ray_query at binding 35 (dc_tlas). Retained meshes are read in place; immediate ones are copied.
// shortcut: everything is rebuilt every frame (PS2 scenes are a few thousand triangles); cache the static
// map parts' structures if the build ever shows up in a profile.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <span>
#include <vector>

#include "gfx/context.hpp"
#include "kazarov/log.hpp"

namespace gfx::detail {

namespace {

PFN_vkCreateAccelerationStructureKHR       create_as = nullptr;
PFN_vkDestroyAccelerationStructureKHR      destroy_as = nullptr;
PFN_vkGetAccelerationStructureBuildSizesKHR build_sizes = nullptr;
PFN_vkCmdBuildAccelerationStructuresKHR    cmd_build = nullptr;
PFN_vkGetAccelerationStructureDeviceAddressKHR as_address = nullptr;
PFN_vkGetBufferDeviceAddress               buffer_address = nullptr;
VkDeviceSize                               scratch_alignment = 256;

// One structure and its buffers; grown, never shrunk.
struct Structure {
    Buffer                     buffer;
    VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
    VkDeviceSize               size = 0;
};

// Per frame in flight: the host writes inputs, the GPU builds into the slot's structures.
struct Slot {
    Buffer    inputs;  // host-visible: transforms, immediate meshes' vertices and indices, the instance
    Buffer    scratch;
    Structure blas, tlas;
    uint64_t  built_serial = 0; // g.frame_serial of the last build
};

std::array<Slot, kFramesInFlight> slots;
VkAccelerationStructureKHR         current = VK_NULL_HANDLE;
bool                               loaded = false;

template <typename T> T Load(const char *name) { return reinterpret_cast<T>(vkGetDeviceProcAddr(g.device, name)); }

bool LoadCommands() {
    if (!loaded) {
        create_as = Load<PFN_vkCreateAccelerationStructureKHR>("vkCreateAccelerationStructureKHR");
        destroy_as = Load<PFN_vkDestroyAccelerationStructureKHR>("vkDestroyAccelerationStructureKHR");
        build_sizes = Load<PFN_vkGetAccelerationStructureBuildSizesKHR>("vkGetAccelerationStructureBuildSizesKHR");
        cmd_build = Load<PFN_vkCmdBuildAccelerationStructuresKHR>("vkCmdBuildAccelerationStructuresKHR");
        as_address = Load<PFN_vkGetAccelerationStructureDeviceAddressKHR>("vkGetAccelerationStructureDeviceAddressKHR");
        buffer_address = Load<PFN_vkGetBufferDeviceAddress>("vkGetBufferDeviceAddress");
        VkPhysicalDeviceAccelerationStructurePropertiesKHR properties = {};
        properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
        VkPhysicalDeviceProperties2 all = {};
        all.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        all.pNext = &properties;
        vkGetPhysicalDeviceProperties2(g.physical_device, &all);
        scratch_alignment = std::max<VkDeviceSize>(properties.minAccelerationStructureScratchOffsetAlignment, 1);
        loaded = true;
    }
    return create_as && destroy_as && build_sizes && cmd_build && as_address && buffer_address;
}

VkDeviceAddress Address(const Buffer &buffer) {
    VkBufferDeviceAddressInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
    info.buffer = buffer.buffer;
    return buffer_address(g.device, &info);
}

void Release(Buffer &buffer) {
    if (buffer.buffer != VK_NULL_HANDLE) {
        DeferDestroy([old = buffer]() mutable { DestroyBuffer(old); });
    }
    buffer = {};
}

void Release(Structure &s) {
    if (s.handle != VK_NULL_HANDLE) {
        DeferDestroy([handle = s.handle] { destroy_as(g.device, handle, nullptr); });
    }
    s.handle = VK_NULL_HANDLE;
    s.size = 0;
    Release(s.buffer);
}

// A buffer of at least size bytes (half again when it grows, so a scene that grows by a little does not
// reallocate every frame).
void Ensure(Buffer &buffer, VkDeviceSize size, VkBufferUsageFlags usage, bool host_visible) {
    if (buffer.buffer != VK_NULL_HANDLE && buffer.size >= size) {
        return;
    }
    Release(buffer);
    buffer = CreateBuffer(size + size / 2, usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, host_visible);
}

void EnsureStructure(Structure &s, VkDeviceSize size, VkAccelerationStructureTypeKHR type) {
    if (s.handle != VK_NULL_HANDLE && s.size >= size) {
        return;
    }
    Release(s);
    Ensure(s.buffer, size, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, false);
    VkAccelerationStructureCreateInfoKHR info = {};
    info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
    info.buffer = s.buffer.buffer;
    info.size = s.buffer.size;
    info.type = type;
    Check(create_as(g.device, &info, nullptr, &s.handle), "vkCreateAccelerationStructureKHR");
    s.size = s.buffer.size;
}

VkDeviceAddress ScratchAddress(Slot &slot, VkDeviceSize size) {
    Ensure(slot.scratch, size + scratch_alignment, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false);
    VkDeviceAddress address = Address(slot.scratch);
    return (address + scratch_alignment - 1) / scratch_alignment * scratch_alignment;
}

// Before a build: every earlier write (mesh uploads, the previous build) and read (a pack's ray queries) is done.
// After it: the packs' fragment shaders and the next build read it.
void Barrier(VkCommandBuffer cmd, bool before) {
    VkMemoryBarrier2 barrier = {};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
    if (before) {
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT | VK_ACCESS_2_MEMORY_READ_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    } else {
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        barrier.srcAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        barrier.dstAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR;
    }
    VkDependencyInfo dependency = {};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(cmd, &dependency);
}

VkDeviceSize AlignUp(VkDeviceSize v, VkDeviceSize a) { return (v + a - 1) / a * a; }

} // namespace

VkAccelerationStructureKHR RayTraceScene() { return current; }

void RayTraceBuild(VkCommandBuffer cmd, std::span<const SceneMesh> scene, const double clip_to_world[16]) {
    if (!g.ray_query || !LoadCommands()) {
        return;
    }
    Slot &slot = slots[g.frame_slot];
    if (slot.built_serial == g.frame_serial && slot.tlas.handle != VK_NULL_HANDLE) {
        // A second pack point in the same frame: the host inputs are already taken by the first build.
        current = slot.tlas.handle;
        return;
    }

    // What goes in: each draw's transform, and where its vertices and indices are.
    struct Item {
        VkTransformMatrixKHR transform;
        const SceneMesh     *mesh;
        Mesh                *retained;
        uint32_t             vertex_count, first_index, index_count;
        VkDeviceSize         vertex_at = 0, index_at = 0; // immediate meshes: offsets into slot.inputs
    };
    std::vector<Item> items;
    items.reserve(scene.size());
    VkDeviceSize immediate_bytes = 0;
    for (const SceneMesh &mesh : scene) {
        if (mesh.constants == nullptr) {
            continue;
        }
        Item item = {};
        item.mesh = &mesh;
        if (mesh.mesh != kNullMesh) {
            item.retained = LookupMesh(mesh.mesh);
            if (item.retained == nullptr || mesh.first_index + mesh.index_count > item.retained->index_count) {
                continue;
            }
            item.vertex_count = item.retained->vertex_count;
            item.first_index = mesh.first_index;
            item.index_count = mesh.index_count;
        } else {
            if (mesh.vertices.empty() || mesh.indices.empty()) {
                continue;
            }
            item.vertex_count = static_cast<uint32_t>(mesh.vertices.size());
            item.index_count = static_cast<uint32_t>(mesh.indices.size());
            item.vertex_at = AlignUp(immediate_bytes, 16);
            item.index_at = AlignUp(item.vertex_at + mesh.vertices.size_bytes(), 16);
            immediate_bytes = item.index_at + mesh.indices.size_bytes();
        }
        if (item.index_count < 3 || item.vertex_count == 0) {
            continue;
        }
        // Object to the pack's world: clip_to_world * mvp, affine when the draw used the scene's camera.
        double mvp[16], m[16];
        std::copy(mesh.constants->mvp, mesh.constants->mvp + 16, mvp);
        for (int c = 0; c < 4; c++) {
            for (int r = 0; r < 4; r++) {
                double sum = 0.0;
                for (int k = 0; k < 4; k++) {
                    sum += clip_to_world[k * 4 + r] * mvp[c * 4 + k];
                }
                m[c * 4 + r] = sum;
            }
        }
        const double w = m[15];
        if (!std::isfinite(w) || std::fabs(w) < 1e-12 ||
            std::fabs(m[3]) + std::fabs(m[7]) + std::fabs(m[11]) > 1e-4 * std::fabs(w)) {
            continue; // another camera's draw (menus' own 3D): not part of this world
        }
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 4; c++) {
                item.transform.matrix[r][c] = static_cast<float>(m[c * 4 + r] / w);
            }
        }
        items.push_back(item);
    }

    // Host inputs: transforms (16-byte aligned), immediate meshes, then the one instance.
    const VkDeviceSize transforms_at = 0;
    const VkDeviceSize immediates_at = AlignUp(items.size() * sizeof(VkTransformMatrixKHR), 16);
    const VkDeviceSize instance_at = AlignUp(immediates_at + immediate_bytes, 16);
    const VkDeviceSize input_bytes = instance_at + sizeof(VkAccelerationStructureInstanceKHR);
    Ensure(slot.inputs, input_bytes,
           VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR, true);
    uint8_t              *host = slot.inputs.memory.mapped;
    const VkDeviceAddress inputs = Address(slot.inputs);

    std::vector<VkAccelerationStructureGeometryKHR>       geometries(items.size());
    std::vector<VkAccelerationStructureBuildRangeInfoKHR> ranges(items.size());
    std::vector<uint32_t>                                 counts(items.size());
    for (size_t i = 0; i < items.size(); i++) {
        Item &item = items[i];
        std::memcpy(host + transforms_at + i * sizeof(VkTransformMatrixKHR), &item.transform, sizeof(item.transform));
        VkDeviceAddress vertices, indices;
        if (item.retained != nullptr) {
            vertices = Address(item.retained->buffer);
            indices = vertices + static_cast<VkDeviceSize>(item.retained->vertex_count) * sizeof(Vertex3D);
        } else {
            std::memcpy(host + immediates_at + item.vertex_at, item.mesh->vertices.data(), item.mesh->vertices.size_bytes());
            std::memcpy(host + immediates_at + item.index_at, item.mesh->indices.data(), item.mesh->indices.size_bytes());
            vertices = inputs + immediates_at + item.vertex_at;
            indices = inputs + immediates_at + item.index_at;
        }
        VkAccelerationStructureGeometryKHR &geometry = geometries[i];
        geometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
        geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
        // shortcut: every draw is opaque, cutouts (leaves, fences) included, as the shadow map treats them.
        geometry.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
        VkAccelerationStructureGeometryTrianglesDataKHR &triangles = geometry.geometry.triangles;
        triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
        triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT; // Vertex3D::position comes first
        triangles.vertexData.deviceAddress = vertices;
        triangles.vertexStride = sizeof(Vertex3D);
        triangles.maxVertex = item.vertex_count - 1;
        triangles.indexType = VK_INDEX_TYPE_UINT32;
        triangles.indexData.deviceAddress = indices;
        triangles.transformData.deviceAddress = inputs + transforms_at + i * sizeof(VkTransformMatrixKHR);
        counts[i] = item.index_count / 3;
        ranges[i].primitiveCount = counts[i];
        ranges[i].primitiveOffset = item.first_index * sizeof(uint32_t);
    }

    Barrier(cmd, true);
    VkAccelerationStructureBuildSizesInfoKHR sizes = {};
    sizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    VkAccelerationStructureBuildGeometryInfoKHR build = {};
    build.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    build.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
    build.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;

    // The scene's triangles.
    VkDeviceAddress blas_address = 0;
    if (!items.empty()) {
        build.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
        build.geometryCount = static_cast<uint32_t>(geometries.size());
        build.pGeometries = geometries.data();
        build_sizes(g.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &build, counts.data(), &sizes);
        EnsureStructure(slot.blas, sizes.accelerationStructureSize, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR);
        build.dstAccelerationStructure = slot.blas.handle;
        build.scratchData.deviceAddress = ScratchAddress(slot, sizes.buildScratchSize);
        const VkAccelerationStructureBuildRangeInfoKHR *range_list = ranges.data();
        cmd_build(cmd, 1, &build, &range_list);
        VkAccelerationStructureDeviceAddressInfoKHR info = {};
        info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
        info.accelerationStructure = slot.blas.handle;
        blas_address = as_address(g.device, &info);
        // The top level reads the bottom level (and the scratch is reused).
        Barrier(cmd, true);
    }

    // The world: that one instance, or none.
    VkAccelerationStructureInstanceKHR instance = {};
    instance.transform.matrix[0][0] = instance.transform.matrix[1][1] = instance.transform.matrix[2][2] = 1.0f;
    instance.mask = 0xFF;
    instance.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
    instance.accelerationStructureReference = blas_address;
    std::memcpy(host + instance_at, &instance, sizeof(instance));
    VkAccelerationStructureGeometryKHR top = {};
    top.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    top.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    top.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    top.geometry.instances.data.deviceAddress = inputs + instance_at;
    const uint32_t instance_count = items.empty() ? 0u : 1u;
    build.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    build.geometryCount = 1;
    build.pGeometries = &top;
    build.dstAccelerationStructure = VK_NULL_HANDLE;
    sizes = {};
    sizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    const uint32_t one = 1; // sized for one instance even when empty, so the structure is made once
    build_sizes(g.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &build, &one, &sizes);
    EnsureStructure(slot.tlas, sizes.accelerationStructureSize, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR);
    build.dstAccelerationStructure = slot.tlas.handle;
    build.scratchData.deviceAddress = ScratchAddress(slot, sizes.buildScratchSize);
    VkAccelerationStructureBuildRangeInfoKHR        top_range = {instance_count, 0, 0, 0};
    const VkAccelerationStructureBuildRangeInfoKHR *top_list = &top_range;
    cmd_build(cmd, 1, &build, &top_list);
    Barrier(cmd, false);

    slot.built_serial = g.frame_serial;
    current = slot.tlas.handle;
    static const bool debug = std::getenv("KZ_SHADERPACK_DEBUG") != nullptr;
    static uint32_t   counter = 0;
    if (debug && counter++ % 120 == 0) {
        size_t triangles = 0;
        for (uint32_t c : counts) {
            triangles += c;
        }
        kz::Logf(kz::LogLevel::Info, "gfx", "raytrace: {} of {} draws, {} triangles", items.size(), scene.size(), triangles);
    }
}

void RayTraceShutdown() {
    if (!loaded) {
        return;
    }
    for (Slot &slot : slots) {
        for (Structure *s : {&slot.blas, &slot.tlas}) {
            if (s->handle != VK_NULL_HANDLE) {
                destroy_as(g.device, s->handle, nullptr);
            }
            if (s->buffer.buffer != VK_NULL_HANDLE) {
                DestroyBuffer(s->buffer);
            }
        }
        for (Buffer *b : {&slot.inputs, &slot.scratch}) {
            if (b->buffer != VK_NULL_HANDLE) {
                DestroyBuffer(*b);
            }
        }
        slot = {};
    }
    current = VK_NULL_HANDLE;
    loaded = false;
}

} // namespace gfx::detail
