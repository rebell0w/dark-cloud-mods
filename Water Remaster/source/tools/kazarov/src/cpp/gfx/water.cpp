// Water Remaster mod: the scene's water, drawn over a copy of the scene's colour and depth (gfx/water.hpp).
//
// displaylist.cpp queues the water draws in a row and flushes them before whatever else comes: the colour and the
// depth are copied once, then every queued mesh is drawn with shaders/water_remaster.vert and .frag, which read the
// copies. KZ_WATER=0 leaves the game's own water.

#include "gfx/water.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "gfx/context.hpp"
#include "shaders/water_remaster.frag.spv.hpp"
#include "shaders/water_remaster.vert.spv.hpp"

namespace gfx {

namespace {

using namespace detail;

constexpr uint32_t kMaxDraws = 1024; // a frame's water meshes; the ones past it are drawn as they were

// One draw's record, as water_remaster.vert and .frag read it.
struct Record {
    float mvp[16];
    float world_to_clip[16];
    float clip_to_world[16];
    float model[3][4]; // rows
    float eye[4];      // w: time in seconds
    float sun[4];      // towards the strongest light; w: how much of the game's own opacity is left (fades)
    float sun_color[4];
    float ambient[4];
    float shallow[4]; // w: clarity
    float deep[4];    // w: waves
    float zenith[4];  // w: 1 where the vertex normals are ripples
    float horizon[4]; // w: glitter
    float fog[4];
    float fog_color[4]; // w: 1 with fog
    float screen[4];    // image size; 1/16 logical pixel in clip units, as mesh.vert snaps to
};
static_assert(sizeof(Record) == 416);

struct Queued {
    MeshHandle                mesh;
    uint32_t                  first_index, index_count;
    std::span<const Vertex3D> vertices;
    std::span<const uint32_t> indices;
    const DrawState          *state;
    uint32_t                  record;
    int                       kind; // WaterLook::Kind
};

// shortcut: these live until the process ends, as the device is never made anew; free them if it ever is.
struct Pass {
    bool                  tried = false;
    VkPipeline            pipeline = VK_NULL_HANDLE;
    VkPipelineLayout      layout = VK_NULL_HANDLE;
    VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
    VkDescriptorPool      pool = VK_NULL_HANDLE;
    VkSampler             linear = VK_NULL_HANDLE, nearest = VK_NULL_HANDLE;
    VkDescriptorSet       sets[kFramesInFlight] = {};
    Buffer                records[kFramesInFlight];
    Image                 color, depth, tested; // the scene's copies, and a depth of its own for water that writes none
    VkImageView           depth_view = VK_NULL_HANDLE;
    uint64_t              serial = 0; // the frame the slot's records and set are for
    uint32_t              used = 0;
    std::vector<Queued>   queue;
} p;

VkSampler MakeSampler(VkFilter filter) {
    VkSamplerCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    info.magFilter = info.minFilter = filter;
    info.addressModeU = info.addressModeV = info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler sampler = VK_NULL_HANDLE;
    Check(vkCreateSampler(g.device, &info, nullptr, &sampler), "vkCreateSampler");
    return sampler;
}

VkShaderModule Module(const uint32_t *code, size_t bytes) {
    VkShaderModuleCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = bytes;
    info.pCode = code;
    VkShaderModule module = VK_NULL_HANDLE;
    Check(vkCreateShaderModule(g.device, &info, nullptr, &module), "vkCreateShaderModule");
    return module;
}

void MakePipeline() {
    VkDescriptorSetLayoutBinding bindings[3] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    VkDescriptorSetLayoutCreateInfo set_info = {};
    set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    set_info.bindingCount = 3;
    set_info.pBindings = bindings;
    Check(vkCreateDescriptorSetLayout(g.device, &set_info, nullptr, &p.set_layout), "vkCreateDescriptorSetLayout");
    VkPipelineLayoutCreateInfo layout_info = {};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout_info.setLayoutCount = 1;
    layout_info.pSetLayouts = &p.set_layout;
    Check(vkCreatePipelineLayout(g.device, &layout_info, nullptr, &p.layout), "vkCreatePipelineLayout");
    VkDescriptorPoolSize sizes[2] = {
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,         kFramesInFlight    },
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kFramesInFlight * 2},
    };
    VkDescriptorPoolCreateInfo pool_info = {};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = kFramesInFlight;
    pool_info.poolSizeCount = 2;
    pool_info.pPoolSizes = sizes;
    Check(vkCreateDescriptorPool(g.device, &pool_info, nullptr, &p.pool), "vkCreateDescriptorPool");
    for (uint32_t slot = 0; slot < kFramesInFlight; slot++) {
        VkDescriptorSetAllocateInfo allocate = {};
        allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        allocate.descriptorPool = p.pool;
        allocate.descriptorSetCount = 1;
        allocate.pSetLayouts = &p.set_layout;
        Check(vkAllocateDescriptorSets(g.device, &allocate, &p.sets[slot]), "vkAllocateDescriptorSets");
        p.records[slot] = CreateBuffer(kMaxDraws * sizeof(Record), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    }
    p.linear = MakeSampler(VK_FILTER_LINEAR);
    p.nearest = MakeSampler(VK_FILTER_NEAREST);

    VkPipelineShaderStageCreateInfo stages[2] = {};
    for (auto &stage : stages) {
        stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stage.pName = "main";
    }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = Module(water_remaster_vert, sizeof(water_remaster_vert));
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = Module(water_remaster_frag, sizeof(water_remaster_frag));
    VkVertexInputBindingDescription   binding = {0, sizeof(Vertex3D), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attributes[2] = {
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex3D, position)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex3D, normal)  },
    };
    VkPipelineVertexInputStateCreateInfo vertex = {};
    vertex.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex.vertexBindingDescriptionCount = 1;
    vertex.pVertexBindingDescriptions = &binding;
    vertex.vertexAttributeDescriptionCount = 2;
    vertex.pVertexAttributeDescriptions = attributes;
    VkPipelineInputAssemblyStateCreateInfo assembly = {};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport = {};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster = {};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample = {};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth = {};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = VK_TRUE; // reverse-Z; the nearest water wins
    depth.depthWriteEnable = VK_TRUE;
    depth.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
    VkPipelineColorBlendAttachmentState blend = {};
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    VkPipelineColorBlendStateCreateInfo blending = {};
    blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blending.attachmentCount = 1;
    blending.pAttachments = &blend;
    VkDynamicState                   dynamic_states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic = {};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamic_states;
    VkPipelineRenderingCreateInfo rendering = {};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &kColorFormat;
    rendering.depthAttachmentFormat = rendering.stencilAttachmentFormat = g.depth_format;
    VkGraphicsPipelineCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.pNext = &rendering;
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &vertex;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &blending;
    info.pDynamicState = &dynamic;
    info.layout = p.layout;
    if (vkCreateGraphicsPipelines(g.device, g.pipeline_cache, 1, &info, nullptr, &p.pipeline) != VK_SUCCESS) {
        p.pipeline = VK_NULL_HANDLE;
        Error("water: cannot create its pipeline; the game's own water stays");
    }
    for (auto &stage : stages) {
        vkDestroyShaderModule(g.device, stage.module, nullptr);
    }
}

// The inverse of a column-major 4x4 (Gauss-Jordan); false when it has none.
bool Invert(double out[16], const double in[16]) {
    double m[4][8];
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            m[r][c] = in[c * 4 + r];
            m[r][c + 4] = r == c ? 1.0 : 0.0;
        }
    }
    for (int c = 0; c < 4; c++) {
        int pivot = c;
        for (int r = c + 1; r < 4; r++) {
            pivot = std::fabs(m[r][c]) > std::fabs(m[pivot][c]) ? r : pivot;
        }
        if (!(std::fabs(m[pivot][c]) > 1e-12)) {
            return false;
        }
        std::swap(m[c], m[pivot]);
        for (int r = 0; r < 4; r++) {
            double k = r == c ? 0.0 : m[r][c] / m[c][c];
            for (int i = 0; i < 8; i++) {
                m[r][i] -= k * m[c][i];
            }
        }
    }
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            out[c * 4 + r] = m[r][c + 4] / m[r][r];
        }
    }
    return true;
}

void Multiply(double out[16], const double a[16], const double b[16]) {
    for (int c = 0; c < 4; c++) {
        for (int r = 0; r < 4; r++) {
            out[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
        }
    }
}

void Unpack(float out[4], uint32_t color) {
    for (int i = 0; i < 3; i++) {
        out[i] = static_cast<float>((color >> (8 * i)) & 0xff) / 255.0f;
    }
}

uint32_t Pack(const uint8_t color[3]) { return color[0] | color[1] << 8 | color[2] << 16; }

bool MakeRecord(Record &r, const MeshConstants &c, const DrawState &state) {
    r = {};
    std::memcpy(r.mvp, c.mvp, sizeof(r.mvp));
    std::memcpy(r.model[0], c.world_uv[0], sizeof(r.model[0]));
    std::memcpy(r.model[1], c.world_uv[1], sizeof(r.model[1]));
    std::memcpy(r.model[2], c.specular, sizeof(r.model[2]));
    // World to clip is mvp without the model; where the world's w and depth rows vanish is the eye.
    double mvp[16], model[16] = {}, object[16], world_to_clip[16], clip_to_world[16];
    std::copy(c.mvp, c.mvp + 16, mvp);
    for (int row = 0; row < 3; row++) {
        for (int column = 0; column < 4; column++) {
            model[column * 4 + row] = r.model[row][column];
        }
    }
    model[15] = 1.0;
    if (!Invert(object, model)) {
        return false;
    }
    Multiply(world_to_clip, mvp, object);
    if (!Invert(clip_to_world, world_to_clip) || std::fabs(clip_to_world[11]) < 1e-12) {
        return false;
    }
    for (int i = 0; i < 16; i++) {
        r.world_to_clip[i] = static_cast<float>(world_to_clip[i]);
        r.clip_to_world[i] = static_cast<float>(clip_to_world[i]);
    }
    for (int i = 0; i < 3; i++) {
        r.eye[i] = static_cast<float>(clip_to_world[8 + i] / clip_to_world[11]);
    }
    // The waves repeat after an hour, long before the shader's floats get coarse.
    r.eye[3] = std::fmod(std::chrono::duration<float>(std::chrono::steady_clock::now().time_since_epoch() % std::chrono::hours(1)).count(), 3600.0f);
    int   best = 0;
    float most = -1.0f;
    for (int i = 0; i < 4; i++) {
        float power = c.light_color[i][0] + c.light_color[i][1] + c.light_color[i][2];
        if (power > most && i < static_cast<int>(c.light_count)) {
            most = power;
            best = i;
        }
    }
    float length = std::sqrt(c.light_direction[best][0] * c.light_direction[best][0] +
                             c.light_direction[best][1] * c.light_direction[best][1] +
                             c.light_direction[best][2] * c.light_direction[best][2]);
    for (int i = 0; i < 3; i++) {
        r.sun[i] = length > 0.0f ? -c.light_direction[best][i] / length : (i == 1 ? 1.0f : 0.0f);
        r.sun_color[i] = std::max(c.light_color[best][i], 0.0f);
        r.ambient[i] = c.ambient[i];
        r.fog_color[i] = static_cast<float>(state.fog_color[i]) / 255.0f;
    }
    r.sun[3] = std::clamp(c.ambient[3], 0.0f, 1.0f);
    Unpack(r.shallow, std::bit_cast<uint32_t>(c.clip_plane[0][0]));
    Unpack(r.deep, std::bit_cast<uint32_t>(c.clip_plane[0][1]));
    Unpack(r.zenith, std::bit_cast<uint32_t>(c.clip_plane[0][2]));
    Unpack(r.horizon, std::bit_cast<uint32_t>(c.clip_plane[0][3]));
    r.shallow[3] = c.clip_plane[1][0];
    r.deep[3] = c.clip_plane[1][1];
    r.zenith[3] = static_cast<int>(c.clip_plane[1][2]) == WaterLook::Sheet ? 1.0f : 0.0f;
    r.horizon[3] = c.clip_plane[1][3];
    std::memcpy(r.fog, c.fog, sizeof(r.fog));
    r.fog_color[3] = state.fog ? 1.0f : 0.0f;
    const Image   &image = MainColorTarget();
    LogicalMapping mapping = MainMapping(image.width, image.height);
    r.screen[0] = static_cast<float>(image.width);
    r.screen[1] = static_cast<float>(image.height);
    r.screen[2] = 2.0f * mapping.scale_x / r.screen[0] / 16.0f;
    r.screen[3] = 2.0f * mapping.scale_y / r.screen[1] / 16.0f;
    return true;
}

void EnsureImages(uint32_t width, uint32_t height) {
    if (p.color.width == width && p.color.height == height) {
        return;
    }
    if (p.color.image != VK_NULL_HANDLE) {
        DeferDestroy([color = p.color, depth = p.depth, tested = p.tested, view = p.depth_view]() mutable {
            vkDestroyImageView(g.device, view, nullptr);
            DestroyImage(color);
            DestroyImage(depth);
            DestroyImage(tested);
        });
    }
    p.color = CreateImage(width, height, 1, kColorFormat, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    p.depth = CreateImage(width, height, 1, g.depth_format, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                                                    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT); // for the read-only depth layout it is read in
    p.tested = CreateImage(width, height, 1, g.depth_format,
                           VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    VkImageViewCreateInfo view = {};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = p.depth.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = g.depth_format;
    view.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    Check(vkCreateImageView(g.device, &view, nullptr, &p.depth_view), "vkCreateImageView");
}

// The slot's records and set start over with each frame.
void StartFrame() {
    if (p.serial == g.frame_serial) {
        return;
    }
    p.serial = g.frame_serial;
    p.used = 0;
    const Image &image = MainColorTarget();
    EnsureImages(image.width, image.height);
    VkDescriptorBufferInfo buffer = {p.records[g.frame_slot].buffer, 0, VK_WHOLE_SIZE};
    VkDescriptorImageInfo  images[2] = {
        {p.linear,  p.color.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL       },
        {p.nearest, p.depth_view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL},
    };
    VkWriteDescriptorSet writes[3] = {};
    for (uint32_t i = 0; i < 3; i++) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = p.sets[g.frame_slot];
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = i == 0 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].pBufferInfo = i == 0 ? &buffer : nullptr;
        writes[i].pImageInfo = i == 0 ? nullptr : &images[i - 1];
    }
    vkUpdateDescriptorSets(g.device, 3, writes, 0, nullptr);
}

bool BindMesh(VkCommandBuffer cmd, const Queued &draw, uint32_t &first, uint32_t &count) {
    if (draw.mesh != kNullMesh) {
        Mesh *mesh = LookupMesh(draw.mesh);
        if (mesh == nullptr || draw.first_index + draw.index_count > mesh->index_count) {
            return false;
        }
        mesh->last_draw_use = g.frame_serial;
        VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &mesh->buffer.buffer, &offset);
        vkCmdBindIndexBuffer(cmd, mesh->buffer.buffer, mesh->vertex_count * sizeof(Vertex3D), VK_INDEX_TYPE_UINT32);
        first = draw.first_index;
        count = draw.index_count;
        return true;
    }
    if (draw.vertices.empty() || draw.indices.empty()) {
        return false;
    }
    TransientSpan vertices = AllocateTransient(draw.vertices.size_bytes(), sizeof(float));
    std::memcpy(vertices.data, draw.vertices.data(), draw.vertices.size_bytes());
    TransientSpan indices = AllocateTransient(draw.indices.size_bytes(), sizeof(uint32_t));
    std::memcpy(indices.data, draw.indices.data(), draw.indices.size_bytes());
    vkCmdBindVertexBuffers(cmd, 0, 1, &vertices.buffer, &vertices.offset);
    vkCmdBindIndexBuffer(cmd, indices.buffer, indices.offset, VK_INDEX_TYPE_UINT32);
    first = 0;
    count = static_cast<uint32_t>(draw.indices.size());
    return true;
}

void CopyImage(VkCommandBuffer cmd, Image &from, Image &to, VkImageAspectFlags aspect) {
    Transition(cmd, from, TransferSrc());
    Transition(cmd, to, TransferDst());
    VkImageCopy copy = {};
    copy.srcSubresource = copy.dstSubresource = {aspect, 0, 0, 1};
    copy.extent = {from.width, from.height, 1};
    vkCmdCopyImage(cmd, from.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
}

VkRect2D Scissor(const DrawState &state, const Image &image) {
    VkRect2D whole = {{0, 0}, {image.width, image.height}};
    if (!state.scissor) {
        return whole;
    }
    LogicalMapping mapping = MainMapping(image.width, image.height);
    LogicalRect    rect = state.extend_scissor ? ExtendRect(state.scissor_rect, ExtentAxes(kMainTarget), LogicalFrame(kMainTarget), mapping)
                                               : state.scissor_rect;
    float w = static_cast<float>(image.width), h = static_cast<float>(image.height);
    float x0 = std::clamp(std::floor(rect.x * mapping.scale_x + mapping.offset_x), 0.0f, w);
    float y0 = std::clamp(std::floor(rect.y * mapping.scale_y + mapping.offset_y), 0.0f, h);
    float x1 = std::clamp(std::ceil((rect.x + rect.w) * mapping.scale_x + mapping.offset_x), x0, w);
    float y1 = std::clamp(std::ceil((rect.y + rect.h) * mapping.scale_y + mapping.offset_y), y0, h);
    return {{static_cast<int32_t>(x0), static_cast<int32_t>(y0)}, {static_cast<uint32_t>(x1 - x0), static_cast<uint32_t>(y1 - y0)}};
}

} // namespace

void SetWater(MeshConstants &c, const float model[4][4], const WaterLook &look) {
    static const bool off = [] {
        const char *text = std::getenv("KZ_WATER");
        return text != nullptr && text[0] == '0';
    }();
    if (off) {
        return;
    }
    // Snow (1<<24) and cloud shadows (1<<25) read the same fields.
    c.flags = (c.flags & ~(kMeshWorldUv | kMeshClip0 | kMeshClip1 | 1u << 24 | 1u << 25)) | kMeshWater;
    for (int axis = 0; axis < 4; axis++) {
        c.world_uv[0][axis] = model[axis][0];
        c.world_uv[1][axis] = model[axis][1];
        c.specular[axis] = model[axis][2];
    }
    c.clip_plane[0][0] = std::bit_cast<float>(Pack(look.shallow));
    c.clip_plane[0][1] = std::bit_cast<float>(Pack(look.deep));
    c.clip_plane[0][2] = std::bit_cast<float>(Pack(look.zenith));
    c.clip_plane[0][3] = std::bit_cast<float>(Pack(look.horizon));
    c.clip_plane[1][0] = look.clarity;
    c.clip_plane[1][1] = look.waves;
    c.clip_plane[1][2] = look.kind;
    c.clip_plane[1][3] = look.glitter;
}

namespace detail {

bool QueueWater(MeshHandle mesh, uint32_t first_index, uint32_t index_count, std::span<const Vertex3D> vertices,
                std::span<const uint32_t> indices, const MeshConstants &constants, const DrawState &state) {
    if ((constants.flags & kMeshWater) == 0 || g.target != kMainTarget) {
        return false;
    }
    if (!p.tried) {
        p.tried = true;
        MakePipeline();
    }
    if (p.pipeline == VK_NULL_HANDLE) {
        return false;
    }
    StartFrame();
    Record record;
    if (p.used == kMaxDraws || !MakeRecord(record, constants, state)) {
        return false;
    }
    std::memcpy(p.records[g.frame_slot].memory.mapped + p.used * sizeof(Record), &record, sizeof(record));
    p.queue.push_back({mesh, first_index, index_count, vertices, indices, &state, p.used++, static_cast<int>(constants.clip_plane[1][2])});
    return true;
}

void FlushWater() {
    if (p.queue.empty()) {
        return;
    }
    EndRendering();
    VkCommandBuffer cmd = DrawCommands();
    Image          &color = MainColorTarget();
    Image          &depth = MainDepth();
    // Water that leaves the depth alone in the game (a wader's legs show) still needs it to hide water behind water.
    if (std::ranges::any_of(p.queue, [](const Queued &draw) { return draw.kind == WaterLook::Sheet; })) {
        std::erase_if(p.queue, [](const Queued &draw) { return draw.kind == WaterLook::Edging; });
    }
    const bool writes = std::ranges::any_of(p.queue, [](const Queued &draw) { return draw.state->depth_write; });
    CopyImage(cmd, color, p.color, VK_IMAGE_ASPECT_COLOR_BIT);
    CopyImage(cmd, depth, p.depth, depth.aspect);
    if (!writes) {
        CopyImage(cmd, depth, p.tested, depth.aspect);
    }
    Image &tested = writes ? depth : p.tested;
    Transition(cmd, p.color, {VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
    Transition(cmd, p.depth, {VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
    Transition(cmd, color, {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT});
    Transition(cmd, tested, {VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                             VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                             VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT});
    VkRenderingAttachmentInfo attachments[2] = {};
    for (int i = 0; i < 2; i++) {
        attachments[i].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        attachments[i].imageView = i == 0 ? color.view : tested.view;
        attachments[i].imageLayout = i == 0 ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        attachments[i].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        attachments[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }
    VkRenderingInfo rendering = {};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea.extent = {color.width, color.height};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &attachments[0];
    rendering.pDepthAttachment = rendering.pStencilAttachment = &attachments[1];
    g.counters.passes++;
    vkCmdBeginRendering(cmd, &rendering);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout, 0, 1, &p.sets[g.frame_slot], 0, nullptr);
    VkViewport viewport = {0.0f, 0.0f, static_cast<float>(color.width), static_cast<float>(color.height), 0.0f, 1.0f};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    for (const Queued &draw : p.queue) {
        uint32_t first, count;
        if (BindMesh(cmd, draw, first, count)) {
            VkRect2D scissor = Scissor(*draw.state, color);
            vkCmdSetScissor(cmd, 0, 1, &scissor);
            vkCmdDrawIndexed(cmd, count, 1, first, 0, draw.record);
            g.counters.mesh_draws++;
        }
    }
    vkCmdEndRendering(cmd);
    p.queue.clear();
    ToRest(cmd, color);
    ToRest(cmd, depth);
    ResetDrawState();
}

} // namespace detail
} // namespace gfx
