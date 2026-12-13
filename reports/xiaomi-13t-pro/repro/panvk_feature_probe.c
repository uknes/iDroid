// SPDX-License-Identifier: GPL-3.0-or-later
// Targeted PanVK feature correctness probe:
// 1) VK_KHR_dynamic_rendering + VK_EXT_shader_tile_image (OpColorAttachmentReadEXT)
// 2) dualSrcBlend on RGBA8, BGRA8, A2R10G10B10_UNORM, RGBA16F
#define VK_NO_PROTOTYPES
#include <dlfcn.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

static const uint32_t kQuadVertSpv[] =
#include "quad_vert.spv.inc"
;
static const uint32_t kPatternFragSpv[] =
#include "pattern_frag.spv.inc"
;
static const uint32_t kTileReadFragSpv[] =
#include "tile_read_frag.spv.inc"
;
static const uint32_t kDualSrcFragSpv[] =
#include "dualsrc_frag.spv.inc"
;

typedef struct {
    float rect[4];
    float color[4];
    float size[2];
    int32_t mode;
    int32_t pad;
} PC;

typedef struct {
    float rect[4];
    float color0[4];
    float color1[4];
} DualPC;

static float f16_to_f32(uint16_t h) {
    uint32_t s = (uint32_t)(h >> 15) << 31;
    uint32_t e = (h >> 10) & 0x1F;
    uint32_t m = h & 0x3FF;
    uint32_t out;
    if (e == 0) {
        if (m == 0) out = s;
        else {
            float v = ldexpf((float)m, -24);
            return s ? -v : v;
        }
    } else if (e == 31) {
        out = s | 0x7F800000u | (m << 13);
    } else {
        out = s | ((e + 112) << 23) | (m << 13);
    }
    float f;
    memcpy(&f, &out, 4);
    return f;
}

static void decode_pixel(VkFormat fmt, const uint8_t *p, float out[4]) {
    if (fmt == VK_FORMAT_R8G8B8A8_UNORM) {
        out[0] = p[0] / 255.f; out[1] = p[1] / 255.f; out[2] = p[2] / 255.f; out[3] = p[3] / 255.f;
    } else if (fmt == VK_FORMAT_B8G8R8A8_UNORM) {
        out[0] = p[2] / 255.f; out[1] = p[1] / 255.f; out[2] = p[0] / 255.f; out[3] = p[3] / 255.f;
    } else if (fmt == VK_FORMAT_A2R10G10B10_UNORM_PACK32) {
        uint32_t w; memcpy(&w, p, 4);
        out[2] = (w & 0x3FF) / 1023.f;
        out[1] = ((w >> 10) & 0x3FF) / 1023.f;
        out[0] = ((w >> 20) & 0x3FF) / 1023.f;
        out[3] = ((w >> 30) & 0x3) / 3.f;
    } else if (fmt == VK_FORMAT_R16G16B16A16_SFLOAT) {
        uint16_t h[4]; memcpy(h, p, 8);
        for (int i = 0; i < 4; i++) out[i] = f16_to_f32(h[i]);
    }
}

static uint32_t fmt_bpp(VkFormat fmt) {
    return fmt == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : 4;
}

static const char *fmt_name(VkFormat fmt) {
    switch (fmt) {
        case VK_FORMAT_R8G8B8A8_UNORM: return "RGBA8_UNORM";
        case VK_FORMAT_B8G8R8A8_UNORM: return "BGRA8_UNORM";
        case VK_FORMAT_A2R10G10B10_UNORM_PACK32: return "A2R10G10B10";
        case VK_FORMAT_R16G16B16A16_SFLOAT: return "RGBA16_SFLOAT";
        default: return "UNKNOWN";
    }
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "Usage: %s <vulkan_loader_so>\n", argv[0]); return 2; }
    setvbuf(stdout, NULL, _IONBF, 0);
    void *loader = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!loader) { fprintf(stderr, "dlopen: %s\n", dlerror()); return 1; }
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(loader, "vkGetInstanceProcAddr");
    PFN_vkCreateInstance vkCreateInstance = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    VkInstance inst;
    if (vkCreateInstance(&ici, NULL, &inst) != VK_SUCCESS) return 1;

#define LI(n) PFN_##n n = (PFN_##n)gipa(inst, #n)
    LI(vkDestroyInstance); LI(vkEnumeratePhysicalDevices); LI(vkGetPhysicalDeviceProperties2);
    LI(vkGetPhysicalDeviceFeatures2); LI(vkGetPhysicalDeviceMemoryProperties);
    LI(vkGetPhysicalDeviceQueueFamilyProperties); LI(vkCreateDevice); LI(vkGetDeviceProcAddr);
#undef LI

    uint32_t pc = 1; VkPhysicalDevice phys;
    vkEnumeratePhysicalDevices(inst, &pc, &phys);
    VkPhysicalDeviceDriverProperties dp = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES };
    VkPhysicalDeviceShaderTileImagePropertiesEXT tip = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_TILE_IMAGE_PROPERTIES_EXT, .pNext = &dp
    };
    VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &tip };
    vkGetPhysicalDeviceProperties2(phys, &p2);

    VkPhysicalDeviceShaderTileImageFeaturesEXT tif = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_TILE_IMAGE_FEATURES_EXT
    };
    VkPhysicalDeviceRasterizationOrderAttachmentAccessFeaturesEXT rof = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_FEATURES_EXT, .pNext = &tif
    };
    VkPhysicalDeviceAttachmentFeedbackLoopLayoutFeaturesEXT flf = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ATTACHMENT_FEEDBACK_LOOP_LAYOUT_FEATURES_EXT, .pNext = &rof
    };
    VkPhysicalDeviceVulkan13Features f13 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .pNext = &flf
    };
    VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f13 };
    vkGetPhysicalDeviceFeatures2(phys, &f2);

    printf("Device: %s (ID %u, %s)\n", p2.properties.deviceName, dp.driverID, dp.driverInfo);
    printf("Features: dynamicRendering=%u dualSrcBlend=%u independentBlend=%u feedbackLoop=%u rasterOrderColor=%u\n",
           f13.dynamicRendering, f2.features.dualSrcBlend, f2.features.independentBlend,
           flf.attachmentFeedbackLoopLayout, rof.rasterizationOrderColorAttachmentAccess);
    printf("TileImage: colorRead=%u coherentAccel=%u helperInv=%u\n",
           tif.shaderTileImageColorReadAccess, tip.shaderTileImageCoherentReadAccelerated,
           tip.shaderTileImageReadFromHelperInvocation);

    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    uint32_t qfc = 0; vkGetPhysicalDeviceQueueFamilyProperties(phys, &qfc, NULL);
    VkQueueFamilyProperties *qfp = calloc(qfc, sizeof(*qfp));
    vkGetPhysicalDeviceQueueFamilyProperties(phys, &qfc, qfp);
    uint32_t qf = 0;
    for (uint32_t i = 0; i < qfc; i++) if (qfp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { qf = i; break; }
    free(qfp);

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = qf, .queueCount = 1, .pQueuePriorities = &prio
    };
    const char *exts[4]; uint32_t extc = 0;
    if (tif.shaderTileImageColorReadAccess) exts[extc++] = VK_EXT_SHADER_TILE_IMAGE_EXTENSION_NAME;
    if (flf.attachmentFeedbackLoopLayout) exts[extc++] = VK_EXT_ATTACHMENT_FEEDBACK_LOOP_LAYOUT_EXTENSION_NAME;
    if (rof.rasterizationOrderColorAttachmentAccess) exts[extc++] = VK_EXT_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_EXTENSION_NAME;

    VkPhysicalDeviceShaderTileImageFeaturesEXT en_tif = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_TILE_IMAGE_FEATURES_EXT,
        .shaderTileImageColorReadAccess = tif.shaderTileImageColorReadAccess,
    };
    VkPhysicalDeviceVulkan13Features en_f13 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .pNext = tif.shaderTileImageColorReadAccess ? &en_tif : NULL,
        .dynamicRendering = VK_TRUE,
        .synchronization2 = VK_TRUE,
    };
    VkPhysicalDeviceFeatures en_core = {
        .dualSrcBlend = f2.features.dualSrcBlend,
        .independentBlend = f2.features.independentBlend,
    };
    VkDeviceCreateInfo dci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &en_f13,
        .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci,
        .enabledExtensionCount = extc, .ppEnabledExtensionNames = exts,
        .pEnabledFeatures = &en_core,
    };
    VkDevice dev;
    VkResult r = vkCreateDevice(phys, &dci, NULL, &dev);
    if (r != VK_SUCCESS) { printf("vkCreateDevice failed: %d\n", r); return 1; }

#define LD(n) PFN_##n n = (PFN_##n)vkGetDeviceProcAddr(dev, #n)
    LD(vkDestroyDevice); LD(vkGetDeviceQueue); LD(vkCreateCommandPool); LD(vkDestroyCommandPool);
    LD(vkAllocateCommandBuffers); LD(vkFreeCommandBuffers); LD(vkBeginCommandBuffer); LD(vkEndCommandBuffer);
    LD(vkCmdPipelineBarrier); LD(vkCmdBeginRendering); LD(vkCmdEndRendering);
    LD(vkCmdBindPipeline); LD(vkCmdPushConstants); LD(vkCmdSetViewport); LD(vkCmdSetScissor);
    LD(vkCmdDraw); LD(vkCmdCopyImageToBuffer); LD(vkQueueSubmit); LD(vkDeviceWaitIdle);
    LD(vkCreateImage); LD(vkDestroyImage); LD(vkGetImageMemoryRequirements); LD(vkBindImageMemory);
    LD(vkCreateImageView); LD(vkDestroyImageView); LD(vkCreateBuffer); LD(vkDestroyBuffer);
    LD(vkGetBufferMemoryRequirements); LD(vkBindBufferMemory); LD(vkAllocateMemory); LD(vkFreeMemory);
    LD(vkMapMemory); LD(vkUnmapMemory); LD(vkCreateShaderModule); LD(vkDestroyShaderModule);
    LD(vkCreatePipelineLayout); LD(vkDestroyPipelineLayout); LD(vkCreateGraphicsPipelines); LD(vkDestroyPipeline);
#undef LD

    VkQueue q; vkGetDeviceQueue(dev, qf, 0, &q);
    VkCommandPool pool;
    VkCommandPoolCreateInfo cpci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = qf };
    vkCreateCommandPool(dev, &cpci, NULL, &pool);

    VkShaderModule vmod, pmod, tmod, dmod;
    VkShaderModuleCreateInfo smci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    smci.codeSize = sizeof(kQuadVertSpv); smci.pCode = kQuadVertSpv; vkCreateShaderModule(dev, &smci, NULL, &vmod);
    smci.codeSize = sizeof(kPatternFragSpv); smci.pCode = kPatternFragSpv; vkCreateShaderModule(dev, &smci, NULL, &pmod);
    smci.codeSize = sizeof(kTileReadFragSpv); smci.pCode = kTileReadFragSpv; vkCreateShaderModule(dev, &smci, NULL, &tmod);
    smci.codeSize = sizeof(kDualSrcFragSpv); smci.pCode = kDualSrcFragSpv; vkCreateShaderModule(dev, &smci, NULL, &dmod);

    VkPushConstantRange pcr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 48 };
    VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
    VkPipelineLayout layout;
    vkCreatePipelineLayout(dev, &plci, NULL, &layout);

    VkFormat fmts[4] = {
        VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM,
        VK_FORMAT_A2R10G10B10_UNORM_PACK32, VK_FORMAT_R16G16B16A16_SFLOAT
    };
    const uint32_t W = 64, H = 64;
    int any_fail = 0;

    for (int fi = 0; fi < 4; fi++) {
        VkFormat fmt = fmts[fi];
        VkImageCreateInfo imci = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = fmt,
            .extent = { W, H, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };
        VkImage img; vkCreateImage(dev, &imci, NULL, &img);
        VkMemoryRequirements mr; vkGetImageMemoryRequirements(dev, img, &mr);
        uint32_t mt = 0;
        for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
            if ((mr.memoryTypeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) { mt = i; break; }
        VkDeviceMemory imem;
        VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = mt };
        vkAllocateMemory(dev, &mai, NULL, &imem);
        vkBindImageMemory(dev, img, imem, 0);
        VkImageView view;
        VkImageViewCreateInfo ivci = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img, .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = fmt, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
        };
        vkCreateImageView(dev, &ivci, NULL, &view);

        // Staging buffer
        VkBuffer buf; VkDeviceMemory bmem;
        VkBufferCreateInfo bci = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 256, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT };
        vkCreateBuffer(dev, &bci, NULL, &buf);
        vkGetBufferMemoryRequirements(dev, buf, &mr);
        uint32_t hmt = 0;
        for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
            if ((mr.memoryTypeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) == (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) { hmt = i; break; }
        mai.allocationSize = mr.size; mai.memoryTypeIndex = hmt;
        vkAllocateMemory(dev, &mai, NULL, &bmem);
        vkBindBufferMemory(dev, buf, bmem, 0);

        VkPipelineRenderingCreateInfo prci = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
            .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt,
        };
        VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
        VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP };
        VkPipelineViewportStateCreateInfo vp = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1 };
        VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1.0f };
        VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
        VkDynamicState ds[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo dyn = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = ds };

        // 1) Tile image read test: clear to (0.2, 0.4, 0.6, 1.0), then draw with OpColorAttachmentReadEXT adding (0.3, 0.2, 0.1, 0.0) -> (0.5, 0.6, 0.7, 1.0)
        if (tif.shaderTileImageColorReadAccess) {
            VkPipelineShaderStageCreateInfo st[2] = {
                { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vmod, .pName = "main" },
                { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = tmod, .pName = "main" },
            };
            VkPipelineColorBlendAttachmentState cba = { .blendEnable = VK_FALSE, .colorWriteMask = 0xF };
            VkPipelineColorBlendStateCreateInfo cb = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &cba };
            VkGraphicsPipelineCreateInfo gpci = {
                .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &prci,
                .stageCount = 2, .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia,
                .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms,
                .pColorBlendState = &cb, .pDynamicState = &dyn, .layout = layout,
            };
            VkPipeline pipe = VK_NULL_HANDLE;
            VkResult pr = vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gpci, NULL, &pipe);
            if (pr != VK_SUCCESS) {
                printf("[FAIL] tile_image %-14s pipeline create failed: %d\n", fmt_name(fmt), pr);
                any_fail = 1;
            } else {
                VkCommandBuffer cmd;
                VkCommandBufferAllocateInfo cai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
                vkAllocateCommandBuffers(dev, &cai, &cmd);
                VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
                vkBeginCommandBuffer(cmd, &bi);
                VkImageMemoryBarrier b = {
                    .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                    .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .image = img, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
                };
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &b);

                VkRenderingAttachmentInfo att = {
                    .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = view,
                    .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                    .clearValue = { .color = { .float32 = {0.2f, 0.4f, 0.6f, 1.0f} } },
                };
                VkRenderingInfo ri = {
                    .sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = { {0, 0}, {W, H} },
                    .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &att,
                };
                vkCmdBeginRendering(cmd, &ri);
                VkViewport vpt = { 0, 0, (float)W, (float)H, 0, 1 };
                VkRect2D scr = { {0, 0}, {W, H} };
                vkCmdSetViewport(cmd, 0, 1, &vpt);
                vkCmdSetScissor(cmd, 0, 1, &scr);
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
                PC pc_data = { {-1,-1,1,1}, {0.3f, 0.2f, 0.1f, 0.0f}, {(float)W, (float)H}, 0, 0 };
                vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc_data), &pc_data);
                // Two draws in same rendering pass: 0.2+0.3+0.1=0.6, 0.4+0.2+0.1=0.7, 0.6+0.1+0.1=0.8
                vkCmdDraw(cmd, 4, 1, 0, 0);
                pc_data.color[0] = 0.1f; pc_data.color[1] = 0.1f; pc_data.color[2] = 0.1f;
                vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc_data), &pc_data);
                vkCmdDraw(cmd, 4, 1, 0, 0);
                vkCmdEndRendering(cmd);

                b.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
                VkBufferImageCopy reg = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageOffset = {32, 32, 0}, .imageExtent = {1, 1, 1} };
                vkCmdCopyImageToBuffer(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &reg);
                vkEndCommandBuffer(cmd);
                VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd };
                vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE);
                vkDeviceWaitIdle(dev);
                vkFreeCommandBuffers(dev, pool, 1, &cmd);

                uint8_t *ptr = NULL; vkMapMemory(dev, bmem, 0, VK_WHOLE_SIZE, 0, (void **)&ptr);
                float got[4] = {0}; decode_pixel(fmt, ptr, got);
                vkUnmapMemory(dev, bmem);
                float exp[4] = {0.6f, 0.7f, 0.8f, 1.0f};
                int ok = fabsf(got[0]-exp[0]) < 0.02f && fabsf(got[1]-exp[1]) < 0.02f &&
                         fabsf(got[2]-exp[2]) < 0.02f && fabsf(got[3]-exp[3]) < 0.05f;
                printf("[%s] tile_image %-14s got=(%.3f,%.3f,%.3f,%.3f) exp=(%.3f,%.3f,%.3f,%.3f)\n",
                       ok ? "PASS" : "FAIL", fmt_name(fmt), got[0], got[1], got[2], got[3], exp[0], exp[1], exp[2], exp[3]);
                if (!ok) any_fail = 1;
                vkDestroyPipeline(dev, pipe, NULL);
            }
        }

        // 2) dualSrcBlend test: clear dst=(0.4, 0.6, 0.8, 1.0), draw src0=(0.1, 0.2, 0.3, 1.0), src1=(0.5, 0.25, 0.75, 1.0)
        // blend: ONE * src0 + ONE_MINUS_SRC1_COLOR * dst = (0.1 + 0.5*0.4, 0.2 + 0.75*0.6, 0.3 + 0.25*0.8) = (0.30, 0.65, 0.50, 1.0)
        if (f2.features.dualSrcBlend) {
            VkPipelineShaderStageCreateInfo st[2] = {
                { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vmod, .pName = "main" },
                { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = dmod, .pName = "main" },
            };
            VkPipelineColorBlendAttachmentState cba = {
                .blendEnable = VK_TRUE,
                .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
                .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR,
                .colorBlendOp = VK_BLEND_OP_ADD,
                .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
                .dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
                .alphaBlendOp = VK_BLEND_OP_ADD,
                .colorWriteMask = 0xF,
            };
            VkPipelineColorBlendStateCreateInfo cb = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &cba };
            VkGraphicsPipelineCreateInfo gpci = {
                .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &prci,
                .stageCount = 2, .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia,
                .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms,
                .pColorBlendState = &cb, .pDynamicState = &dyn, .layout = layout,
            };
            VkPipeline pipe = VK_NULL_HANDLE;
            VkResult pr = vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gpci, NULL, &pipe);
            if (pr != VK_SUCCESS) {
                printf("[FAIL] dual_src   %-14s pipeline create failed: %d\n", fmt_name(fmt), pr);
                any_fail = 1;
            } else {
                VkCommandBuffer cmd;
                VkCommandBufferAllocateInfo cai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
                vkAllocateCommandBuffers(dev, &cai, &cmd);
                VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
                vkBeginCommandBuffer(cmd, &bi);
                VkImageMemoryBarrier b = {
                    .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                    .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .image = img, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
                };
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &b);

                VkRenderingAttachmentInfo att = {
                    .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = view,
                    .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                    .clearValue = { .color = { .float32 = {0.4f, 0.6f, 0.8f, 1.0f} } },
                };
                VkRenderingInfo ri = {
                    .sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = { {0, 0}, {W, H} },
                    .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &att,
                };
                vkCmdBeginRendering(cmd, &ri);
                VkViewport vpt = { 0, 0, (float)W, (float)H, 0, 1 };
                VkRect2D scr = { {0, 0}, {W, H} };
                vkCmdSetViewport(cmd, 0, 1, &vpt);
                vkCmdSetScissor(cmd, 0, 1, &scr);
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
                DualPC dpc = { {-1,-1,1,1}, {0.1f, 0.2f, 0.3f, 1.0f}, {0.5f, 0.25f, 0.75f, 1.0f} };
                vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(dpc), &dpc);
                vkCmdDraw(cmd, 4, 1, 0, 0);
                vkCmdEndRendering(cmd);

                b.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
                VkBufferImageCopy reg = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageOffset = {32, 32, 0}, .imageExtent = {1, 1, 1} };
                vkCmdCopyImageToBuffer(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &reg);
                vkEndCommandBuffer(cmd);
                VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd };
                vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE);
                vkDeviceWaitIdle(dev);
                vkFreeCommandBuffers(dev, pool, 1, &cmd);

                uint8_t *ptr = NULL; vkMapMemory(dev, bmem, 0, VK_WHOLE_SIZE, 0, (void **)&ptr);
                float got[4] = {0}; decode_pixel(fmt, ptr, got);
                vkUnmapMemory(dev, bmem);
                float exp[4] = {0.30f, 0.65f, 0.50f, 1.0f};
                int ok = fabsf(got[0]-exp[0]) < 0.02f && fabsf(got[1]-exp[1]) < 0.02f &&
                         fabsf(got[2]-exp[2]) < 0.02f && fabsf(got[3]-exp[3]) < 0.05f;
                printf("[%s] dual_src   %-14s got=(%.3f,%.3f,%.3f,%.3f) exp=(%.3f,%.3f,%.3f,%.3f)\n",
                       ok ? "PASS" : "FAIL", fmt_name(fmt), got[0], got[1], got[2], got[3], exp[0], exp[1], exp[2], exp[3]);
                if (!ok) any_fail = 1;
                vkDestroyPipeline(dev, pipe, NULL);
            }
        }

        vkDestroyBuffer(dev, buf, NULL); vkFreeMemory(dev, bmem, NULL);
        vkDestroyImageView(dev, view, NULL); vkDestroyImage(dev, img, NULL); vkFreeMemory(dev, imem, NULL);
    }

    (void)fmt_bpp;
    vkDestroyPipelineLayout(dev, layout, NULL);
    vkDestroyShaderModule(dev, vmod, NULL); vkDestroyShaderModule(dev, pmod, NULL);
    vkDestroyShaderModule(dev, tmod, NULL); vkDestroyShaderModule(dev, dmod, NULL);
    vkDestroyCommandPool(dev, pool, NULL);
    vkDestroyDevice(dev, NULL);
    vkDestroyInstance(inst, NULL);
    dlclose(loader);
    return any_fail;
}
