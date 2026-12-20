// Celestial Terra mod: the sky's GPU side (gfx/celestial.hpp).
//
// The clouds are the costly part, so they are not drawn a screen at a time: shaders/celestial_map.frag draws them
// into a map of the whole sky, a few columns each frame, and the sky (celestial_sky.frag) goes over smoothly from the
// last whole map to the one after while the next is made. What that costs does not change with the screen's size, and
// turning the camera never shows a seam. celestial_air.frag lays the mist and distance over the finished world.

#include "gfx/celestial.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <future>
#include <utility>
#include <vector>

#include "gfx/context.hpp"
#include "shaders/celestial.vert.spv.hpp"
#include "shaders/celestial_air.frag.spv.hpp"
#include "shaders/celestial_map.frag.spv.hpp"
#include "shaders/celestial_sky.frag.spv.hpp"

namespace gfx::detail {

namespace {

constexpr uint32_t kMaxLooks = 32; // a frame's draws of the sky; any past them are left out
constexpr int      kNoise = 64;    // texels along the cloud noise
constexpr uint32_t kMapSizes[4][3] = {{2048, 384, 12}, {3072, 640, 16}, {5120, 896, 24}, {8192, 1280, 32}}; // and the frames a map takes
static_assert(sizeof(SkyLook) % 16 == 0);

enum Pass { kMap, kSky, kAir, kPasses };

struct Push {
    uint32_t look;
    float    width, height;
};

// shortcut: these live until the process ends, as the device is never made anew; free them if it ever is.
struct State {
    bool                  tried = false, ready = false;
    VkPipeline            pipelines[kPasses] = {};
    VkPipelineLayout      layout = VK_NULL_HANDLE;
    VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
    VkDescriptorPool      pool = VK_NULL_HANDLE;
    VkSampler             map_sampler = VK_NULL_HANDLE, noise_sampler = VK_NULL_HANDLE, near_sampler = VK_NULL_HANDLE, scene_sampler = VK_NULL_HANDLE;
    VkDescriptorSet       sets[kFramesInFlight] = {};
    Buffer                looks[kFramesInFlight];
    Image                 noise;
    Image                 maps[3]; // [0] the one before, [1] the one after, [2] being made
    Image                 color, depth;
    VkImageView           depth_view = VK_NULL_HANDLE;
    SkyLook               making; // what the map being made is of: it stays one moment's sky however long it takes
    uint32_t              slice = 0, slices = 1, size = UINT32_MAX;
    float                 cut = -1.0f;
    uint64_t              serial = 0;
    uint32_t              used = 0;
} s;

// ---- The cloud noise -------------------------------------------------------------------------------

uint32_t Hash(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    return x ^ (x >> 16);
}
uint32_t CellHash(int x, int y, int z, int cells, uint32_t seed) {
    auto turn = [cells](int v) { return static_cast<uint32_t>(((v % cells) + cells) % cells); };
    return Hash(turn(x) * 73856093u ^ turn(y) * 19349663u ^ turn(z) * 83492791u ^ seed);
}

// How near the closest of the points strewn one to a cell is, 1 on it: the round lumps of a cloud. It tiles.
float Lumps(float x, float y, float z, int cells, uint32_t seed) {
    x *= cells, y *= cells, z *= cells;
    const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y)), iz = static_cast<int>(std::floor(z));
    float     best = 9.0f;
    for (int dz = -1; dz <= 1; dz++) {
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                const uint32_t h = CellHash(ix + dx, iy + dy, iz + dz, cells, seed);
                const float    px = ix + dx + (h & 1023) / 1023.0f - x, py = iy + dy + ((h >> 10) & 1023) / 1023.0f - y, pz = iz + dz + ((h >> 20) & 1023) / 1023.0f - z;
                best = std::min(best, px * px + py * py + pz * pz);
            }
        }
    }
    return 1.0f - std::min(std::sqrt(best), 1.0f);
}
float Smoke(float x, float y, float z, int cells, uint32_t seed) {
    x *= cells, y *= cells, z *= cells;
    const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y)), iz = static_cast<int>(std::floor(z));
    auto      ease = [](float f) { return f * f * (3.0f - 2.0f * f); };
    const float fx = ease(x - ix), fy = ease(y - iy), fz = ease(z - iz);
    float       v = 0.0f;
    for (int k = 0; k < 8; k++) {
        const int a = k & 1, b = (k >> 1) & 1, c = k >> 2;
        v += (a ? fx : 1 - fx) * (b ? fy : 1 - fy) * (c ? fz : 1 - fz) * (CellHash(ix + a, iy + b, iz + c, cells, seed) & 0xffff) / 65535.0f;
    }
    return v;
}

std::vector<uint8_t> MakeNoise() {
    std::vector<uint8_t>           out(kNoise * kNoise * kNoise * 2);
    std::vector<std::future<void>> parts;
    for (int part = 0; part < 4; part++) {
        parts.push_back(std::async(std::launch::async, [part, &out] {
            for (int z = part * kNoise / 4; z < (part + 1) * kNoise / 4; z++) {
                for (int y = 0; y < kNoise; y++) {
                    for (int x = 0; x < kNoise; x++) {
                        const float u = (x + 0.5f) / kNoise, v = (y + 0.5f) / kNoise, w = (z + 0.5f) / kNoise;
                        const float smoke = 0.55f * Smoke(u, v, w, 4, 11) + 0.3f * Smoke(u, v, w, 8, 12) + 0.15f * Smoke(u, v, w, 16, 13);
                        const float lumps = 0.58f * Lumps(u, v, w, 4, 1) + 0.28f * Lumps(u, v, w, 8, 2) + 0.14f * Lumps(u, v, w, 16, 3);
                        const float wisps = 0.55f * Lumps(u, v, w, 8, 4) + 0.3f * Lumps(u, v, w, 16, 5) + 0.15f * Smoke(u, v, w, 32, 6);
                        auto        byte = [](float f) { return static_cast<uint8_t>(std::clamp(f, 0.0f, 1.0f) * 255.0f + 0.5f); };
                        uint8_t    *to = &out[static_cast<size_t>((z * kNoise + y) * kNoise + x) * 2];
                        to[0] = byte((lumps * 0.72f + smoke * 0.4f - 0.2f) * 1.45f);
                        to[1] = byte((wisps - 0.15f) * 1.5f);
                    }
                }
            }
        }));
    }
    for (auto &part : parts) {
        part.get();
    }
    return out;
}

// CreateImage makes flat images only.
Image CreateNoise() {
    Image image;
    image.format = VK_FORMAT_R8G8_UNORM;
    image.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    image.width = image.height = kNoise;
    VkImageCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_3D;
    info.format = image.format;
    info.extent = {kNoise, kNoise, kNoise};
    info.mipLevels = info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    Check(vkCreateImage(g.device, &info, nullptr, &image.image), "vkCreateImage");
    VkMemoryRequirements need;
    vkGetImageMemoryRequirements(g.device, image.image, &need);
    image.memory = AllocateMemory(need, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, false);
    Check(vkBindImageMemory(g.device, image.image, image.memory.memory, image.memory.offset), "vkBindImageMemory");
    VkImageViewCreateInfo view = {};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = image.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_3D;
    view.format = image.format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    Check(vkCreateImageView(g.device, &view, nullptr, &image.view), "vkCreateImageView");
    return image;
}

// ---- Making it -------------------------------------------------------------------------------------

VkSampler MakeSampler(VkFilter filter, VkSamplerAddressMode across, VkSamplerAddressMode up) {
    VkSamplerCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    info.magFilter = info.minFilter = filter;
    info.addressModeU = across;
    info.addressModeV = info.addressModeW = up;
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

VkPipeline MakePipeline(const uint32_t *code, size_t bytes) {
    VkPipelineShaderStageCreateInfo stages[2] = {};
    for (auto &stage : stages) {
        stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stage.pName = "main";
    }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = Module(celestial_vert, sizeof(celestial_vert));
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = Module(code, bytes);
    VkPipelineVertexInputStateCreateInfo vertex = {};
    vertex.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineInputAssemblyStateCreateInfo assembly = {};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport = {};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster = {};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample = {};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth = {};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    VkPipelineColorBlendAttachmentState blend = {};
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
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
    info.layout = s.layout;
    VkPipeline pipeline = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(g.device, g.pipeline_cache, 1, &info, nullptr, &pipeline) != VK_SUCCESS) {
        pipeline = VK_NULL_HANDLE;
        Error("celestial: cannot create a pipeline");
    }
    for (auto &stage : stages) {
        vkDestroyShaderModule(g.device, stage.module, nullptr);
    }
    return pipeline;
}

constexpr ImageState kSampled = {VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
constexpr ImageState kDrawn = {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                               VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};

void Make(VkCommandBuffer cmd) {
    VkDescriptorSetLayoutBinding bindings[6] = {};
    for (uint32_t i = 0; i < 6; i++) {
        bindings[i] = {i, i == 0 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    }
    VkDescriptorSetLayoutCreateInfo set_info = {};
    set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    set_info.bindingCount = 6;
    set_info.pBindings = bindings;
    Check(vkCreateDescriptorSetLayout(g.device, &set_info, nullptr, &s.set_layout), "vkCreateDescriptorSetLayout");
    VkPushConstantRange        range = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Push)};
    VkPipelineLayoutCreateInfo layout_info = {};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout_info.setLayoutCount = 1;
    layout_info.pSetLayouts = &s.set_layout;
    layout_info.pushConstantRangeCount = 1;
    layout_info.pPushConstantRanges = &range;
    Check(vkCreatePipelineLayout(g.device, &layout_info, nullptr, &s.layout), "vkCreatePipelineLayout");
    VkDescriptorPoolSize       sizes[2] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kFramesInFlight}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kFramesInFlight * 5}};
    VkDescriptorPoolCreateInfo pool_info = {};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = kFramesInFlight;
    pool_info.poolSizeCount = 2;
    pool_info.pPoolSizes = sizes;
    Check(vkCreateDescriptorPool(g.device, &pool_info, nullptr, &s.pool), "vkCreateDescriptorPool");
    for (uint32_t slot = 0; slot < kFramesInFlight; slot++) {
        VkDescriptorSetAllocateInfo allocate = {};
        allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        allocate.descriptorPool = s.pool;
        allocate.descriptorSetCount = 1;
        allocate.pSetLayouts = &s.set_layout;
        Check(vkAllocateDescriptorSets(g.device, &allocate, &s.sets[slot]), "vkAllocateDescriptorSets");
        s.looks[slot] = CreateBuffer(kMaxLooks * sizeof(SkyLook), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    }
    s.map_sampler = MakeSampler(VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    s.noise_sampler = MakeSampler(VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_REPEAT);
    s.near_sampler = MakeSampler(VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    s.scene_sampler = MakeSampler(VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    s.pipelines[kMap] = MakePipeline(celestial_map_frag, sizeof(celestial_map_frag));
    s.pipelines[kSky] = MakePipeline(celestial_sky_frag, sizeof(celestial_sky_frag));
    s.pipelines[kAir] = MakePipeline(celestial_air_frag, sizeof(celestial_air_frag));
    s.ready = s.pipelines[kMap] != VK_NULL_HANDLE && s.pipelines[kSky] != VK_NULL_HANDLE && s.pipelines[kAir] != VK_NULL_HANDLE;

    const std::vector<uint8_t> noise = MakeNoise();
    TransientSpan              from = AllocateTransient(noise.size(), 16);
    std::memcpy(from.data, noise.data(), noise.size());
    s.noise = CreateNoise();
    Transition(cmd, s.noise, TransferDst());
    VkBufferImageCopy copy = {};
    copy.bufferOffset = from.offset;
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {kNoise, kNoise, kNoise};
    vkCmdCopyBufferToImage(cmd, from.buffer, s.noise.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    Transition(cmd, s.noise, kSampled);
}

// ---- A frame ---------------------------------------------------------------------------------------

bool Invert(double out[16], const float in[16]) { // column-major (Gauss-Jordan)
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
            const double k = r == c ? 0.0 : m[r][c] / m[c][c];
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

uint32_t Keep(const SkyLook &look) {
    std::memcpy(s.looks[g.frame_slot].memory.mapped + s.used * sizeof(SkyLook), &look, sizeof(look));
    return s.used++;
}

void Draw(VkCommandBuffer cmd, Pass pass, Image &to, uint32_t look, VkRect2D part) {
    Transition(cmd, to, kDrawn);
    VkRenderingAttachmentInfo attachment = {};
    attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    attachment.imageView = to.view;
    attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo rendering = {};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea = part;
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &attachment;
    g.counters.passes++;
    vkCmdBeginRendering(cmd, &rendering);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.pipelines[pass]);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.layout, 0, 1, &s.sets[g.frame_slot], 0, nullptr);
    const Push push = {look, static_cast<float>(to.width), static_cast<float>(to.height)};
    vkCmdPushConstants(cmd, s.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    const VkViewport viewport = {0.0f, 0.0f, push.width, push.height, 0.0f, 1.0f};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &part);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
}

void EnsureScene(uint32_t width, uint32_t height) {
    if (s.color.width == width && s.color.height == height) {
        return;
    }
    if (s.color.image != VK_NULL_HANDLE) {
        DeferDestroy([color = s.color, depth = s.depth, view = s.depth_view]() mutable {
            vkDestroyImageView(g.device, view, nullptr);
            DestroyImage(color);
            DestroyImage(depth);
        });
    }
    s.color = CreateImage(width, height, 1, kColorFormat, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    // Never drawn to, but the read-only depth layout asks for the attachment bit.
    s.depth = CreateImage(width, height, 1, g.depth_format, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    VkImageViewCreateInfo view = {};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = s.depth.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = g.depth_format;
    view.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    Check(vkCreateImageView(g.device, &view, nullptr, &s.depth_view), "vkCreateImageView");
}

void WriteSet() {
    VkDescriptorBufferInfo buffer = {s.looks[g.frame_slot].buffer, 0, VK_WHOLE_SIZE};
    VkDescriptorImageInfo  images[5] = {
        {s.map_sampler,   s.maps[0].view, kSampled.layout                                },
        {s.map_sampler,   s.maps[1].view, kSampled.layout                                },
        {s.noise_sampler, s.noise.view,   kSampled.layout                                },
        {s.scene_sampler, s.color.view,   kSampled.layout                                },
        {s.near_sampler,  s.depth_view,   VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL},
    };
    VkWriteDescriptorSet writes[6] = {};
    for (uint32_t i = 0; i < 6; i++) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = s.sets[g.frame_slot];
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = i == 0 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].pBufferInfo = i == 0 ? &buffer : nullptr;
        writes[i].pImageInfo = i == 0 ? nullptr : &images[i - 1];
    }
    vkUpdateDescriptorSets(g.device, 6, writes, 0, nullptr);
}

// Once a frame, before its sky: the cloud maps move on by a few columns, or are made whole when the sky is another one
// altogether (a place loaded, the hour jumped).
void StartFrame(VkCommandBuffer cmd, const SkyLook &look) {
    s.serial = g.frame_serial;
    s.used = 0;
    const Image &main = MainColorTarget();
    EnsureScene(main.width, main.height);
    const uint32_t size = static_cast<uint32_t>(std::clamp(look.kind[1], 0.0f, 3.0f));
    if (size != s.size) {
        for (Image &map : s.maps) {
            if (map.image != VK_NULL_HANDLE) {
                DeferDestroy([old = map]() mutable { DestroyImage(old); });
            }
            map = CreateImage(kMapSizes[size][0], kMapSizes[size][1], 1, kColorFormat, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        }
        s.size = size;
        s.slices = kMapSizes[size][2];
        s.cut = look.kind[2] - 1.0f;
    }
    const bool whole = s.cut != look.kind[2];
    if (!whole && s.slice == s.slices) { // the map being made is whole: on to the next
        std::swap(s.maps[0], s.maps[1]);
        std::swap(s.maps[1], s.maps[2]);
        s.slice = 0;
    }
    if (whole) {
        s.cut = look.kind[2];
        s.slice = 0;
        std::swap(s.maps[0], s.maps[2]); // the map behind the one shown may still be on its way to the screen
    }
    for (int i = 0; i < 3; i++) {
        if (s.maps[i].state.layout == VK_IMAGE_LAYOUT_UNDEFINED) {
            Transition(cmd, s.maps[i], TransferDst());
            const VkClearColorValue       clear = {{0.0f, 0.0f, 0.0f, 1.0f}};
            const VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdClearColorImage(cmd, s.maps[i].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clear, 1, &all);
        }
    }
    for (Image *image : {&s.maps[0], &s.maps[1], &s.color}) {
        Transition(cmd, *image, kSampled);
    }
    Transition(cmd, s.depth, {VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
    const uint32_t width = kMapSizes[size][0], height = kMapSizes[size][1];
    if (whole) {
        // Both shown maps are this moment's. The set is written once a frame, so the map is drawn with it as it will be.
        WriteSet();
        SkyLook quick = look; // in fewer steps, as it is all in one frame: the next map has them all
        quick.air[3] *= 0.5f;
        Draw(cmd, kMap, s.maps[0], Keep(quick), {{0, 0}, {width, height}});
        Transition(cmd, s.maps[0], TransferSrc());
        Transition(cmd, s.maps[1], TransferDst());
        VkImageCopy all = {};
        all.srcSubresource = all.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        all.extent = {width, height, 1};
        vkCmdCopyImage(cmd, s.maps[0].image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.maps[1].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &all);
        Transition(cmd, s.maps[0], kSampled);
        Transition(cmd, s.maps[1], kSampled);
        return;
    }
    WriteSet();
    if (s.slice == 0) {
        s.making = look;
    }
    const uint32_t from = width * s.slice / s.slices, to = width * (s.slice + 1) / s.slices;
    Draw(cmd, kMap, s.maps[2], Keep(s.making), {{static_cast<int32_t>(from), 0}, {to - from, height}});
    s.slice++;
}

} // namespace

void DrawCelestial(std::span<const Vertex3D> packed, const MeshConstants &constants) {
    if (g.target != kMainTarget || packed.size_bytes() < sizeof(SkyLook)) {
        return;
    }
    SkyLook look;
    std::memcpy(&look, packed.data(), sizeof(look));
    const bool air = look.air[2] > 0.5f;
    double     back[16];
    if (!Invert(back, constants.mvp) || std::fabs(back[11]) < 1e-12) {
        return;
    }
    for (int i = 0; i < 16; i++) {
        look.world_to_clip[i] = constants.mvp[i];
        look.clip_to_world[i] = static_cast<float>(back[i]);
    }
    for (int i = 0; i < 3; i++) {
        look.eye[i] = static_cast<float>(back[8 + i] / back[11]);
    }
    EndRendering();
    VkCommandBuffer cmd = DrawCommands();
    if (!s.tried) {
        s.tried = true;
        Make(cmd);
    }
    if (!s.ready) {
        ResetDrawState();
        return;
    }
    if (s.serial != g.frame_serial) {
        StartFrame(cmd, look);
    }
    if (s.used < kMaxLooks) {
        Image &color = MainColorTarget(), &depth = MainDepth();
        look.eye[3] = static_cast<float>(s.slice) / static_cast<float>(s.slices);
        if (air) {
            auto copy = [cmd](Image &from, Image &to, VkImageAspectFlags aspect) {
                Transition(cmd, from, TransferSrc());
                Transition(cmd, to, TransferDst());
                VkImageCopy whole = {};
                whole.srcSubresource = whole.dstSubresource = {aspect, 0, 0, 1};
                whole.extent = {from.width, from.height, 1};
                vkCmdCopyImage(cmd, from.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &whole);
            };
            copy(color, s.color, VK_IMAGE_ASPECT_COLOR_BIT);
            copy(depth, s.depth, depth.aspect);
            Transition(cmd, s.color, kSampled);
            Transition(cmd, s.depth, {VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
            ToRest(cmd, depth);
        }
        Draw(cmd, air ? kAir : kSky, color, Keep(look), {{0, 0}, {color.width, color.height}});
        ToRest(cmd, color);
    }
    ResetDrawState();
}

} // namespace gfx::detail
