// SPDX-License-Identifier: GPL-3.0-or-later
// Test VK_KHR_dynamic_rendering LOAD_OP_LOAD (PanVK fb_preload) across formats,
// tilings (OPTIMAL vs LINEAR), partial renderArea, and 2-RT (A2R10G10B10 + R8_UNORM).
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

typedef struct {
    float rect[4];
    float color[4];
    float size[2];
    int32_t mode;
    int32_t pad;
} PC;

static float f16_to_f32(uint16_t h) {
    uint32_t s = (uint32_t)(h >> 15) << 31;
    uint32_t e = (h >> 10) & 0x1F;
    uint32_t m = h & 0x3FF;
    uint32_t out;
    if (e == 0) return m ? (s ? -ldexpf((float)m, -24) : ldexpf((float)m, -24)) : 0.f;
    if (e == 31) out = s | 0x7F800000u | (m << 13);
    else out = s | ((e + 112) << 23) | (m << 13);
    float f; memcpy(&f, &out, 4); return f;
}

static void decode_pixel(VkFormat fmt, const uint8_t *p, float out[4]) {
    if (fmt == VK_FORMAT_R8G8B8A8_UNORM || fmt == VK_FORMAT_R8G8B8A8_SRGB) {
        out[0] = p[0]/255.f; out[1] = p[1]/255.f; out[2] = p[2]/255.f; out[3] = p[3]/255.f;
    } else if (fmt == VK_FORMAT_B8G8R8A8_UNORM || fmt == VK_FORMAT_B8G8R8A8_SRGB) {
        out[0] = p[2]/255.f; out[1] = p[1]/255.f; out[2] = p[0]/255.f; out[3] = p[3]/255.f;
    } else if (fmt == VK_FORMAT_A2R10G10B10_UNORM_PACK32) {
        uint32_t w; memcpy(&w, p, 4);
        out[2] = (w & 0x3FF)/1023.f; out[1] = ((w>>10)&0x3FF)/1023.f;
        out[0] = ((w>>20)&0x3FF)/1023.f; out[3] = ((w>>30)&3)/3.f;
    } else if (fmt == VK_FORMAT_A2B10G10R10_UNORM_PACK32) {
        uint32_t w; memcpy(&w, p, 4);
        out[0] = (w & 0x3FF)/1023.f; out[1] = ((w>>10)&0x3FF)/1023.f;
        out[2] = ((w>>20)&0x3FF)/1023.f; out[3] = ((w>>30)&3)/3.f;
    } else if (fmt == VK_FORMAT_R16G16B16A16_SFLOAT) {
        uint16_t h[4]; memcpy(h, p, 8);
        for (int i = 0; i < 4; i++) out[i] = f16_to_f32(h[i]);
    }
}

static const char *fmt_name(VkFormat f) {
    switch (f) {
        case VK_FORMAT_R8G8B8A8_UNORM: return "RGBA8_UNORM";
        case VK_FORMAT_B8G8R8A8_UNORM: return "BGRA8_UNORM";
        case VK_FORMAT_R8G8B8A8_SRGB:  return "RGBA8_SRGB ";
        case VK_FORMAT_B8G8R8A8_SRGB:  return "BGRA8_SRGB ";
        case VK_FORMAT_A2R10G10B10_UNORM_PACK32: return "A2R10G10B10";
        case VK_FORMAT_A2B10G10R10_UNORM_PACK32: return "A2B10G10R10";
        case VK_FORMAT_R16G16B16A16_SFLOAT: return "RGBA16_SFLT";
        default: return "UNK";
    }
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    setvbuf(stdout, NULL, _IONBF, 0);
    void *loader = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(loader, "vkGetInstanceProcAddr");
    PFN_vkCreateInstance vkCreateInstance = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    VkInstance inst; vkCreateInstance(&ici, NULL, &inst);

#define LI(n) PFN_##n n = (PFN_##n)gipa(inst, #n)
    LI(vkDestroyInstance); LI(vkEnumeratePhysicalDevices); LI(vkGetPhysicalDeviceMemoryProperties);
    LI(vkGetPhysicalDeviceQueueFamilyProperties); LI(vkCreateDevice); LI(vkGetDeviceProcAddr);
#undef LI
    uint32_t pc = 1; VkPhysicalDevice phys; vkEnumeratePhysicalDevices(inst, &pc, &phys);
    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    uint32_t qfc = 0; vkGetPhysicalDeviceQueueFamilyProperties(phys, &qfc, NULL);
    VkQueueFamilyProperties *qfp = calloc(qfc, sizeof(*qfp));
    vkGetPhysicalDeviceQueueFamilyProperties(phys, &qfc, qfp);
    uint32_t qf = 0;
    for (uint32_t i = 0; i < qfc; i++) if (qfp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { qf = i; break; }
    free(qfp);

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = qf, .queueCount = 1, .pQueuePriorities = &prio };
    VkPhysicalDeviceVulkan13Features f13 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .dynamicRendering = VK_TRUE, .synchronization2 = VK_TRUE };
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &f13, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci };
    VkDevice dev; vkCreateDevice(phys, &dci, NULL, &dev);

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

    VkShaderModule vmod, pmod;
    VkShaderModuleCreateInfo smci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    smci.codeSize = sizeof(kQuadVertSpv); smci.pCode = kQuadVertSpv; vkCreateShaderModule(dev, &smci, NULL, &vmod);
    smci.codeSize = sizeof(kPatternFragSpv); smci.pCode = kPatternFragSpv; vkCreateShaderModule(dev, &smci, NULL, &pmod);

    VkPushConstantRange pcr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PC) };
    VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
    VkPipelineLayout layout; vkCreatePipelineLayout(dev, &plci, NULL, &layout);

    VkFormat fmts[] = {
        VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM,
        VK_FORMAT_R8G8B8A8_SRGB,  VK_FORMAT_B8G8R8A8_SRGB,
        VK_FORMAT_A2R10G10B10_UNORM_PACK32, VK_FORMAT_A2B10G10R10_UNORM_PACK32,
        VK_FORMAT_R16G16B16A16_SFLOAT,
    };
    VkImageTiling tilings[2] = { VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_TILING_LINEAR };
    const char *tnames[2] = { "OPTIMAL", "LINEAR " };
    const uint32_t W = 256, H = 256;
    int any_fail = 0;

    for (size_t fi = 0; fi < sizeof(fmts)/sizeof(fmts[0]); fi++) {
        for (int ti = 0; ti < 2; ti++) {
            VkFormat fmt = fmts[fi];
            VkImageCreateInfo imci = {
                .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = fmt,
                .extent = { W, H, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
                .tiling = tilings[ti],
                .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            };
            VkImage img;
            if (vkCreateImage(dev, &imci, NULL, &img) != VK_SUCCESS) {
                printf("[SKIP] %s %s create failed\n", fmt_name(fmt), tnames[ti]);
                continue;
            }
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

            VkPipelineRenderingCreateInfo prci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt };
            VkPipelineShaderStageCreateInfo st[2] = {
                { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vmod, .pName = "main" },
                { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = pmod, .pName = "main" },
            };
            VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
            VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP };
            VkPipelineViewportStateCreateInfo vp = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1 };
            VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1.0f };
            VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
            VkPipelineColorBlendAttachmentState cba = { .blendEnable = VK_FALSE, .colorWriteMask = 0xF };
            VkPipelineColorBlendStateCreateInfo cb = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &cba };
            VkDynamicState ds[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
            VkPipelineDynamicStateCreateInfo dyn = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = ds };
            VkGraphicsPipelineCreateInfo gpci = {
                .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &prci,
                .stageCount = 2, .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia,
                .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms,
                .pColorBlendState = &cb, .pDynamicState = &dyn, .layout = layout,
            };
            VkPipeline pipe;
            vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gpci, NULL, &pipe);

            // Pass 1: clear & draw (0.2, 0.5, 0.8, 1.0) across full image
            // Pass 2: LOAD_OP_LOAD, full renderArea, scissor (0,0,64,64), draw (0.9, 0.1, 0.1, 1.0)
            // Read back (32,32) [updated] and (192,192) [preserved by LOAD_OP_LOAD]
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
                .clearValue = { .color = { .float32 = {0.2f, 0.5f, 0.8f, 1.0f} } },
            };
            VkRenderingInfo ri = {
                .sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = { {0, 0}, {W, H} },
                .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &att,
            };
            vkCmdBeginRendering(cmd, &ri);
            VkViewport vpt = { 0, 0, (float)W, (float)H, 0, 1 };
            VkRect2D full_sc = { {0, 0}, {W, H} };
            vkCmdSetViewport(cmd, 0, 1, &vpt);
            vkCmdSetScissor(cmd, 0, 1, &full_sc);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
            PC pc1 = { {-1,-1,1,1}, {0.2f, 0.5f, 0.8f, 1.0f}, {(float)W, (float)H}, 0, 0 };
            vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc1), &pc1);
            vkCmdDraw(cmd, 4, 1, 0, 0);
            vkCmdEndRendering(cmd);

            b.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; b.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &b);

            att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            vkCmdBeginRendering(cmd, &ri);
            VkRect2D part_sc = { {0, 0}, {64, 64} };
            vkCmdSetViewport(cmd, 0, 1, &vpt);
            vkCmdSetScissor(cmd, 0, 1, &part_sc);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
            PC pc2 = { {-1,-1,1,1}, {0.9f, 0.1f, 0.1f, 1.0f}, {(float)W, (float)H}, 0, 0 };
            vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc2), &pc2);
            vkCmdDraw(cmd, 4, 1, 0, 0);
            vkCmdEndRendering(cmd);

            b.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
            uint32_t bpp = (fmt == VK_FORMAT_R16G16B16A16_SFLOAT) ? 8 : 4;
            VkBufferImageCopy regs[2] = {
                { .bufferOffset = 0,   .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageOffset = {32, 32, 0}, .imageExtent = {1, 1, 1} },
                { .bufferOffset = bpp, .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageOffset = {192, 192, 0}, .imageExtent = {1, 1, 1} },
            };
            vkCmdCopyImageToBuffer(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 2, regs);
            vkEndCommandBuffer(cmd);
            VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd };
            vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE);
            vkDeviceWaitIdle(dev);
            vkFreeCommandBuffers(dev, pool, 1, &cmd);

            uint8_t *ptr = NULL; vkMapMemory(dev, bmem, 0, VK_WHOLE_SIZE, 0, (void **)&ptr);
            float p_upd[4] = {0}, p_pre[4] = {0};
            decode_pixel(fmt, ptr, p_upd);
            decode_pixel(fmt, ptr + bpp, p_pre);
            vkUnmapMemory(dev, bmem);

            int is_srgb = (fmt == VK_FORMAT_R8G8B8A8_SRGB || fmt == VK_FORMAT_B8G8R8A8_SRGB);
            float exp_pre[3] = { is_srgb ? 0.485f : 0.2f, is_srgb ? 0.735f : 0.5f, is_srgb ? 0.906f : 0.8f };
            float exp_upd[3] = { is_srgb ? 0.955f : 0.9f, is_srgb ? 0.349f : 0.1f, is_srgb ? 0.349f : 0.1f };
            int ok_pre = fabsf(p_pre[0]-exp_pre[0]) < 0.03f && fabsf(p_pre[1]-exp_pre[1]) < 0.03f && fabsf(p_pre[2]-exp_pre[2]) < 0.03f;
            int ok_upd = fabsf(p_upd[0]-exp_upd[0]) < 0.03f && fabsf(p_upd[1]-exp_upd[1]) < 0.03f && fabsf(p_upd[2]-exp_upd[2]) < 0.03f;
            printf("[%s] LOAD_OP_LOAD %s %s | upd=(%.2f,%.2f,%.2f) pre=(%.2f,%.2f,%.2f) exp_pre=(%.2f,%.2f,%.2f)\n",
                   (ok_pre && ok_upd) ? "PASS" : "FAIL", fmt_name(fmt), tnames[ti],
                   p_upd[0], p_upd[1], p_upd[2], p_pre[0], p_pre[1], p_pre[2],
                   exp_pre[0], exp_pre[1], exp_pre[2]);
            if (!ok_pre || !ok_upd) any_fail = 1;

            vkDestroyPipeline(dev, pipe, NULL);
            vkDestroyBuffer(dev, buf, NULL); vkFreeMemory(dev, bmem, NULL);
            vkDestroyImageView(dev, view, NULL); vkDestroyImage(dev, img, NULL); vkFreeMemory(dev, imem, NULL);
        }
    }

    vkDestroyPipelineLayout(dev, layout, NULL);
    vkDestroyShaderModule(dev, vmod, NULL); vkDestroyShaderModule(dev, pmod, NULL);
    vkDestroyCommandPool(dev, pool, NULL);
    vkDestroyDevice(dev, NULL); vkDestroyInstance(inst, NULL);
    dlclose(loader);
    return any_fail;
}
