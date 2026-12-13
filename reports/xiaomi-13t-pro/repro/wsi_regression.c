// SPDX-License-Identifier: GPL-3.0-or-later
// Multi-frame Vulkan WSI + PanVK rendering correctness regression suite for Xiaomi 13T Pro.
#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_ANDROID_KHR
#include <android/hardware_buffer.h>
#include <dlfcn.h>
#include <errno.h>
#include <math.h>
#include <media/NdkImageReader.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <vulkan/vulkan.h>

static const uint32_t kQuadVertSpv[] =
#include "quad_vert.spv.inc"
;
static const uint32_t kPatternFragSpv[] =
#include "pattern_frag.spv.inc"
;
static const uint32_t kSampleFragSpv[] =
#include "sample_frag.spv.inc"
;

typedef struct {
    float rect[4];
    float color[4];
    float size[2];
    int32_t mode;
    int32_t pad;
} PushConstants;

typedef struct {
    int x, y;
    uint8_t r, g, b, a;
    int tol;
} SampleCheck;

typedef struct {
    const char *name;
    int passed;
    int vk_bad;
    int gles_bad;
    int max_err;
    double mean_err;
    int total_samples;
} TestResult;

#define MAX_TESTS 32
static TestResult g_results[MAX_TESTS];
static int g_num_results = 0;

typedef struct {
    uint32_t seq;
    uint32_t img_idx;
    uint64_t ahb_id;
    int acquire_fence_valid;
    int vk_bad;
    int gles_bad;
    double submit_ms;
    double present_ms;
} FrameRecord;

#define MAX_FRAMES 128
static FrameRecord g_frames[MAX_FRAMES];
static int g_num_frames = 0;

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

typedef int (*PFN_AHB_getId)(const AHardwareBuffer *, uint64_t *);
static PFN_AHB_getId pfn_ahb_get_id = NULL;

// EGL context kept alive across all frames to avoid overhead
typedef struct {
    EGLDisplay display;
    EGLSurface surface;
    EGLContext context;
    PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC get_buffer;
    PFNEGLCREATEIMAGEKHRPROC create_image;
    PFNEGLDESTROYIMAGEKHRPROC destroy_image;
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC texture_image;
} GlesCtx;

static int gles_init(GlesCtx *g) {
    memset(g, 0, sizeof(*g));
    g->display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (g->display == EGL_NO_DISPLAY || !eglInitialize(g->display, NULL, NULL)) return 1;
    const EGLint choose[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE,
    };
    EGLConfig config;
    EGLint count = 0;
    if (!eglChooseConfig(g->display, choose, &config, 1, &count) || count != 1) return 1;
    const EGLint pbuffer[] = { EGL_WIDTH, 4, EGL_HEIGHT, 4, EGL_NONE };
    const EGLint attrs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    g->surface = eglCreatePbufferSurface(g->display, config, pbuffer);
    g->context = eglCreateContext(g->display, config, EGL_NO_CONTEXT, attrs);
    if (g->surface == EGL_NO_SURFACE || g->context == EGL_NO_CONTEXT ||
        !eglMakeCurrent(g->display, g->surface, g->surface, g->context)) return 1;
    g->get_buffer = (PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC)eglGetProcAddress("eglGetNativeClientBufferANDROID");
    g->create_image = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    g->destroy_image = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
    g->texture_image = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
    return (!g->get_buffer || !g->create_image || !g->destroy_image || !g->texture_image);
}

static void gles_fini(GlesCtx *g) {
    if (g->display != EGL_NO_DISPLAY) {
        eglMakeCurrent(g->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (g->context != EGL_NO_CONTEXT) eglDestroyContext(g->display, g->context);
        if (g->surface != EGL_NO_SURFACE) eglDestroySurface(g->display, g->surface);
        eglTerminate(g->display);
    }
}

static int gles_check_samples(GlesCtx *g, AHardwareBuffer *ahb, int height,
                              const SampleCheck *checks, int nchecks,
                              int *out_bad, int *out_max_err, double *out_sum_err,
                              int verbose) {
    (void)height;
    EGLImageKHR img = g->create_image(g->display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID,
                                      g->get_buffer(ahb), NULL);
    if (img == EGL_NO_IMAGE_KHR) {
        printf("  [GLES] eglCreateImageKHR failed: 0x%x\n", eglGetError());
        *out_bad += nchecks;
        return 1;
    }
    GLuint tex = 0, fbo = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    g->texture_image(GL_TEXTURE_2D, img);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (st != GL_FRAMEBUFFER_COMPLETE) {
        printf("  [GLES] FBO incomplete: 0x%x\n", st);
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &tex);
        g->destroy_image(g->display, img);
        *out_bad += nchecks;
        return 1;
    }
    int bad = 0;
    for (int i = 0; i < nchecks; i++) {
        uint8_t rgba[4] = {0};
        glReadPixels(checks[i].x, checks[i].y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        GLenum err = glGetError();
        int dr = abs((int)rgba[0] - (int)checks[i].r);
        int dg = abs((int)rgba[1] - (int)checks[i].g);
        int db = abs((int)rgba[2] - (int)checks[i].b);
        int da = abs((int)rgba[3] - (int)checks[i].a);
        int mx = dr; if (dg > mx) mx = dg; if (db > mx) mx = db; if (da > mx) mx = da;
        if (mx > *out_max_err) *out_max_err = mx;
        *out_sum_err += (dr + dg + db + da) / 4.0;
        if (err || mx > checks[i].tol) {
            bad++;
            if (verbose && bad <= 4) {
                printf("  [GLES FAIL] (%d,%d): got=(%u,%u,%u,%u) exp=(%u,%u,%u,%u) tol=%d glErr=0x%x\n",
                       checks[i].x, checks[i].y, rgba[0], rgba[1], rgba[2], rgba[3],
                       checks[i].r, checks[i].g, checks[i].b, checks[i].a, checks[i].tol, err);
            }
        }
    }
    *out_bad += bad;
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &tex);
    g->destroy_image(g->display, img);
    return bad != 0;
}

// Vulkan function table
typedef struct {
    PFN_vkGetInstanceProcAddr get_inst;
    PFN_vkGetDeviceProcAddr get_dev;
    VkInstance instance;
    VkPhysicalDevice phys;
    VkPhysicalDeviceMemoryProperties mem_props;
    VkDevice device;
    uint32_t qfamily;
    VkQueue queue;
    VkCommandPool pool;
    VkShaderModule vert_mod, pat_frag_mod, samp_frag_mod;
    VkPipelineLayout pat_layout, samp_layout;
    VkDescriptorSetLayout samp_dsl;
    VkDescriptorPool desc_pool;
    VkSampler sampler;

#define F(name) PFN_##name name
    F(vkCreateInstance);
    F(vkDestroyInstance);
    F(vkEnumeratePhysicalDevices);
    F(vkGetPhysicalDeviceProperties2);
    F(vkGetPhysicalDeviceMemoryProperties);
    F(vkGetPhysicalDeviceQueueFamilyProperties);
    F(vkGetPhysicalDeviceSurfaceSupportKHR);
    F(vkGetPhysicalDeviceSurfaceCapabilitiesKHR);
    F(vkGetPhysicalDeviceSurfaceFormatsKHR);
    F(vkCreateAndroidSurfaceKHR);
    F(vkDestroySurfaceKHR);
    F(vkCreateDevice);
    F(vkDestroyDevice);
    F(vkGetDeviceQueue);
    F(vkCreateSwapchainKHR);
    F(vkDestroySwapchainKHR);
    F(vkGetSwapchainImagesKHR);
    F(vkAcquireNextImageKHR);
    F(vkQueuePresentKHR);
    F(vkCreateCommandPool);
    F(vkDestroyCommandPool);
    F(vkAllocateCommandBuffers);
    F(vkFreeCommandBuffers);
    F(vkResetCommandBuffer);
    F(vkBeginCommandBuffer);
    F(vkEndCommandBuffer);
    F(vkCmdPipelineBarrier);
    F(vkCmdClearColorImage);
    F(vkCmdBeginRenderPass);
    F(vkCmdEndRenderPass);
    F(vkCmdBindPipeline);
    F(vkCmdBindDescriptorSets);
    F(vkCmdPushConstants);
    F(vkCmdSetViewport);
    F(vkCmdSetScissor);
    F(vkCmdDraw);
    F(vkCmdCopyImageToBuffer);
    F(vkCreateSemaphore);
    F(vkDestroySemaphore);
    F(vkCreateFence);
    F(vkDestroyFence);
    F(vkWaitForFences);
    F(vkResetFences);
    F(vkQueueSubmit);
    F(vkDeviceWaitIdle);
    F(vkCreateImage);
    F(vkDestroyImage);
    F(vkGetImageMemoryRequirements);
    F(vkBindImageMemory);
    F(vkCreateImageView);
    F(vkDestroyImageView);
    F(vkCreateBuffer);
    F(vkDestroyBuffer);
    F(vkGetBufferMemoryRequirements);
    F(vkBindBufferMemory);
    F(vkAllocateMemory);
    F(vkFreeMemory);
    F(vkMapMemory);
    F(vkUnmapMemory);
    F(vkInvalidateMappedMemoryRanges);
    F(vkCreateRenderPass);
    F(vkDestroyRenderPass);
    F(vkCreateFramebuffer);
    F(vkDestroyFramebuffer);
    F(vkCreateShaderModule);
    F(vkDestroyShaderModule);
    F(vkCreatePipelineLayout);
    F(vkDestroyPipelineLayout);
    F(vkCreateGraphicsPipelines);
    F(vkDestroyPipeline);
    F(vkCreateDescriptorSetLayout);
    F(vkDestroyDescriptorSetLayout);
    F(vkCreateDescriptorPool);
    F(vkDestroyDescriptorPool);
    F(vkAllocateDescriptorSets);
    F(vkUpdateDescriptorSets);
    F(vkCreateSampler);
    F(vkDestroySampler);
#undef F
} VkCtx;

static uint32_t find_mem_type(VkCtx *v, uint32_t bits, VkMemoryPropertyFlags req) {
    for (uint32_t i = 0; i < v->mem_props.memoryTypeCount; i++) {
        if ((bits & (1u << i)) && (v->mem_props.memoryTypes[i].propertyFlags & req) == req)
            return i;
    }
    return UINT32_MAX;
}

static VkShaderModule make_shader(VkCtx *v, const uint32_t *code, size_t bytes) {
    VkShaderModuleCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = bytes,
        .pCode = code,
    };
    VkShaderModule m = VK_NULL_HANDLE;
    v->vkCreateShaderModule(v->device, &ci, NULL, &m);
    return m;
}

static VkRenderPass make_rp(VkCtx *v, VkFormat fmt, VkAttachmentLoadOp load_op,
                            VkImageLayout init_layout, VkImageLayout final_layout) {
    VkAttachmentDescription att = {
        .format = fmt,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .loadOp = load_op,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout = init_layout,
        .finalLayout = final_layout,
    };
    VkAttachmentReference ref = { .attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sub = {
        .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .colorAttachmentCount = 1,
        .pColorAttachments = &ref,
    };
    VkRenderPassCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .attachmentCount = 1, .pAttachments = &att,
        .subpassCount = 1, .pSubpasses = &sub,
    };
    VkRenderPass rp = VK_NULL_HANDLE;
    v->vkCreateRenderPass(v->device, &ci, NULL, &rp);
    return rp;
}

static VkPipeline make_gfx_pipe(VkCtx *v, VkRenderPass rp, VkPipelineLayout layout,
                                VkShaderModule frag, int blend) {
    VkPipelineShaderStageCreateInfo stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = v->vert_mod, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = frag, .pName = "main" },
    };
    VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
    };
    VkPipelineViewportStateCreateInfo vp = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1, .scissorCount = 1,
    };
    VkPipelineRasterizationStateCreateInfo rs = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE,
        .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f,
    };
    VkPipelineMultisampleStateCreateInfo ms = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
    };
    VkPipelineColorBlendAttachmentState cba = {
        .blendEnable = blend ? VK_TRUE : VK_FALSE,
        .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
        .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .colorBlendOp = VK_BLEND_OP_ADD,
        .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
        .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .alphaBlendOp = VK_BLEND_OP_ADD,
        .colorWriteMask = 0xF,
    };
    VkPipelineColorBlendStateCreateInfo cb = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = 1, .pAttachments = &cba,
    };
    VkDynamicState dyn_states[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dyn = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = 2, .pDynamicStates = dyn_states,
    };
    VkGraphicsPipelineCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .stageCount = 2, .pStages = stages,
        .pVertexInputState = &vi, .pInputAssemblyState = &ia,
        .pViewportState = &vp, .pRasterizationState = &rs,
        .pMultisampleState = &ms, .pColorBlendState = &cb,
        .pDynamicState = &dyn, .layout = layout, .renderPass = rp, .subpass = 0,
    };
    VkPipeline p = VK_NULL_HANDLE;
    v->vkCreateGraphicsPipelines(v->device, VK_NULL_HANDLE, 1, &ci, NULL, &p);
    return p;
}

static void record_barrier(VkCtx *v, VkCommandBuffer cmd, VkImage img,
                           VkImageLayout old_l, VkImageLayout new_l,
                           VkAccessFlags src_a, VkAccessFlags dst_a,
                           VkPipelineStageFlags src_s, VkPipelineStageFlags dst_s) {
    VkImageMemoryBarrier b = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = src_a, .dstAccessMask = dst_a,
        .oldLayout = old_l, .newLayout = new_l,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = img,
        .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
    };
    v->vkCmdPipelineBarrier(cmd, src_s, dst_s, 0, 0, NULL, 0, NULL, 1, &b);
}

// Read back a small set of pixels from a VkImage (must be in TRANSFER_SRC_OPTIMAL) via staging buffer
static int vk_readback_samples(VkCtx *v, VkImage img, VkFormat fmt,
                               const SampleCheck *checks, int nchecks,
                               int *out_bad, int *out_max_err, double *out_sum_err,
                               int verbose) {
    VkDeviceSize buf_sz = (VkDeviceSize)nchecks * 4;
    VkBuffer buf = VK_NULL_HANDLE;
    VkBufferCreateInfo bci = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = buf_sz < 256 ? 256 : buf_sz,
        .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    if (v->vkCreateBuffer(v->device, &bci, NULL, &buf) != VK_SUCCESS) return 1;
    VkMemoryRequirements mr;
    v->vkGetBufferMemoryRequirements(v->device, buf, &mr);
    uint32_t mt = find_mem_type(v, mr.memoryTypeBits,
                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mt == UINT32_MAX) mt = find_mem_type(v, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = mt };
    if (v->vkAllocateMemory(v->device, &mai, NULL, &mem) != VK_SUCCESS) return 1;
    v->vkBindBufferMemory(v->device, buf, mem, 0);

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkCommandBufferAllocateInfo cai = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = v->pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1,
    };
    v->vkAllocateCommandBuffers(v->device, &cai, &cmd);
    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    v->vkBeginCommandBuffer(cmd, &bi);
    for (int i = 0; i < nchecks; i++) {
        VkBufferImageCopy reg = {
            .bufferOffset = (VkDeviceSize)i * 4,
            .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
            .imageOffset = { checks[i].x, checks[i].y, 0 },
            .imageExtent = { 1, 1, 1 },
        };
        v->vkCmdCopyImageToBuffer(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &reg);
    }
    v->vkEndCommandBuffer(cmd);
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd };
    v->vkQueueSubmit(v->queue, 1, &si, VK_NULL_HANDLE);
    v->vkDeviceWaitIdle(v->device);
    v->vkFreeCommandBuffers(v->device, v->pool, 1, &cmd);

    uint8_t *ptr = NULL;
    v->vkMapMemory(v->device, mem, 0, VK_WHOLE_SIZE, 0, (void **)&ptr);
    int is_bgra = (fmt == VK_FORMAT_B8G8R8A8_UNORM || fmt == VK_FORMAT_B8G8R8A8_SRGB);
    int bad = 0;
    for (int i = 0; i < nchecks; i++) {
        uint8_t r = is_bgra ? ptr[i*4 + 2] : ptr[i*4 + 0];
        uint8_t g = ptr[i*4 + 1];
        uint8_t b = is_bgra ? ptr[i*4 + 0] : ptr[i*4 + 2];
        uint8_t a = ptr[i*4 + 3];
        int dr = abs((int)r - (int)checks[i].r);
        int dg = abs((int)g - (int)checks[i].g);
        int db = abs((int)b - (int)checks[i].b);
        int da = abs((int)a - (int)checks[i].a);
        int mx = dr; if (dg > mx) mx = dg; if (db > mx) mx = db; if (da > mx) mx = da;
        if (mx > *out_max_err) *out_max_err = mx;
        *out_sum_err += (dr + dg + db + da) / 4.0;
        if (mx > checks[i].tol) {
            bad++;
            if (verbose && bad <= 4) {
                printf("  [VK FAIL] (%d,%d): got=(%u,%u,%u,%u) exp=(%u,%u,%u,%u) tol=%d\n",
                       checks[i].x, checks[i].y, r, g, b, a,
                       checks[i].r, checks[i].g, checks[i].b, checks[i].a, checks[i].tol);
            }
        }
    }
    *out_bad += bad;
    v->vkUnmapMemory(v->device, mem);
    v->vkDestroyBuffer(v->device, buf, NULL);
    v->vkFreeMemory(v->device, mem, NULL);
    return bad != 0;
}

typedef struct {
    uint32_t width, height;
    AImageReader *reader;
    ANativeWindow *window;
    VkSurfaceKHR surface;
    VkSwapchainKHR chain;
    VkFormat format;
    uint32_t img_count;
    VkImage *images;
    VkImageView *views;
    VkRenderPass rp_clear;
    VkRenderPass rp_load;
    VkFramebuffer *fbs_clear;
    VkFramebuffer *fbs_load;
    VkPipeline pipe_pat;
    VkPipeline pipe_blend;
    VkPipeline pipe_samp;
    VkSemaphore avail, ready;
    int supports_transfer_src;
} SwapchainBundle;

static int swapchain_create(VkCtx *v, SwapchainBundle *sc, uint32_t w, uint32_t h) {
    memset(sc, 0, sizeof(*sc));
    sc->width = w; sc->height = h;
    const uint64_t usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY;
    if (AImageReader_newWithUsage((int32_t)w, (int32_t)h, AIMAGE_FORMAT_RGBA_8888, usage, 8, &sc->reader) != AMEDIA_OK)
        return 1;
    if (AImageReader_getWindow(sc->reader, &sc->window) != AMEDIA_OK) return 1;
    VkAndroidSurfaceCreateInfoKHR sci = {
        .sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR, .window = sc->window,
    };
    if (v->vkCreateAndroidSurfaceKHR(v->instance, &sci, NULL, &sc->surface) != VK_SUCCESS) return 1;
    VkSurfaceCapabilitiesKHR caps;
    if (v->vkGetPhysicalDeviceSurfaceCapabilitiesKHR(v->phys, sc->surface, &caps) != VK_SUCCESS) return 1;
    sc->supports_transfer_src = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    uint32_t fc = 0;
    v->vkGetPhysicalDeviceSurfaceFormatsKHR(v->phys, sc->surface, &fc, NULL);
    VkSurfaceFormatKHR *fmts = calloc(fc, sizeof(*fmts));
    v->vkGetPhysicalDeviceSurfaceFormatsKHR(v->phys, sc->surface, &fc, fmts);
    VkSurfaceFormatKHR chosen = { VK_FORMAT_UNDEFINED, 0 };
    for (uint32_t i = 0; i < fc; i++) {
        if (fmts[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR &&
            (fmts[i].format == VK_FORMAT_R8G8B8A8_UNORM || fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM)) {
            chosen = fmts[i]; break;
        }
    }
    free(fmts);
    if (chosen.format == VK_FORMAT_UNDEFINED) return 1;
    sc->format = chosen.format;
    VkImageUsageFlags img_usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (sc->supports_transfer_src) img_usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    uint32_t min_imgs = caps.minImageCount < 3 ? 3 : caps.minImageCount;
    if (caps.maxImageCount > 0 && min_imgs > caps.maxImageCount) min_imgs = caps.maxImageCount;
    VkSwapchainCreateInfoKHR cci = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = sc->surface, .minImageCount = min_imgs,
        .imageFormat = chosen.format, .imageColorSpace = chosen.colorSpace,
        .imageExtent = caps.currentExtent, .imageArrayLayers = 1,
        .imageUsage = img_usage, .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = caps.currentTransform,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        .presentMode = VK_PRESENT_MODE_FIFO_KHR, .clipped = VK_TRUE,
    };
    if (v->vkCreateSwapchainKHR(v->device, &cci, NULL, &sc->chain) != VK_SUCCESS) return 1;
    v->vkGetSwapchainImagesKHR(v->device, sc->chain, &sc->img_count, NULL);
    sc->images = calloc(sc->img_count, sizeof(VkImage));
    sc->views = calloc(sc->img_count, sizeof(VkImageView));
    sc->fbs_clear = calloc(sc->img_count, sizeof(VkFramebuffer));
    sc->fbs_load = calloc(sc->img_count, sizeof(VkFramebuffer));
    v->vkGetSwapchainImagesKHR(v->device, sc->chain, &sc->img_count, sc->images);

    sc->rp_clear = make_rp(v, sc->format, VK_ATTACHMENT_LOAD_OP_CLEAR,
                           VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    sc->rp_load = make_rp(v, sc->format, VK_ATTACHMENT_LOAD_OP_LOAD,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    sc->pipe_pat = make_gfx_pipe(v, sc->rp_clear, v->pat_layout, v->pat_frag_mod, 0);
    sc->pipe_blend = make_gfx_pipe(v, sc->rp_load, v->pat_layout, v->pat_frag_mod, 1);
    sc->pipe_samp = make_gfx_pipe(v, sc->rp_clear, v->samp_layout, v->samp_frag_mod, 0);

    for (uint32_t i = 0; i < sc->img_count; i++) {
        VkImageViewCreateInfo ivci = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = sc->images[i], .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = sc->format,
            .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
        };
        v->vkCreateImageView(v->device, &ivci, NULL, &sc->views[i]);
        VkFramebufferCreateInfo fbci = {
            .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
            .renderPass = sc->rp_clear, .attachmentCount = 1, .pAttachments = &sc->views[i],
            .width = w, .height = h, .layers = 1,
        };
        v->vkCreateFramebuffer(v->device, &fbci, NULL, &sc->fbs_clear[i]);
        fbci.renderPass = sc->rp_load;
        v->vkCreateFramebuffer(v->device, &fbci, NULL, &sc->fbs_load[i]);
    }
    VkSemaphoreCreateInfo smci = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    v->vkCreateSemaphore(v->device, &smci, NULL, &sc->avail);
    v->vkCreateSemaphore(v->device, &smci, NULL, &sc->ready);
    return 0;
}

static void swapchain_destroy(VkCtx *v, SwapchainBundle *sc) {
    v->vkDeviceWaitIdle(v->device);
    if (sc->avail) v->vkDestroySemaphore(v->device, sc->avail, NULL);
    if (sc->ready) v->vkDestroySemaphore(v->device, sc->ready, NULL);
    for (uint32_t i = 0; i < sc->img_count; i++) {
        if (sc->fbs_clear[i]) v->vkDestroyFramebuffer(v->device, sc->fbs_clear[i], NULL);
        if (sc->fbs_load[i]) v->vkDestroyFramebuffer(v->device, sc->fbs_load[i], NULL);
        if (sc->views[i]) v->vkDestroyImageView(v->device, sc->views[i], NULL);
    }
    free(sc->fbs_clear); free(sc->fbs_load); free(sc->views); free(sc->images);
    if (sc->pipe_pat) v->vkDestroyPipeline(v->device, sc->pipe_pat, NULL);
    if (sc->pipe_blend) v->vkDestroyPipeline(v->device, sc->pipe_blend, NULL);
    if (sc->pipe_samp) v->vkDestroyPipeline(v->device, sc->pipe_samp, NULL);
    if (sc->rp_clear) v->vkDestroyRenderPass(v->device, sc->rp_clear, NULL);
    if (sc->rp_load) v->vkDestroyRenderPass(v->device, sc->rp_load, NULL);
    if (sc->chain) v->vkDestroySwapchainKHR(v->device, sc->chain, NULL);
    if (sc->surface) v->vkDestroySurfaceKHR(v->instance, sc->surface, NULL);
    if (sc->reader) AImageReader_delete(sc->reader);
}

static int acquire_and_verify(VkCtx *v, SwapchainBundle *sc, GlesCtx *gles,
                              uint32_t img_idx, double submit_ms, double present_ms,
                              const SampleCheck *checks, int nchecks,
                              int do_vk_readback,
                              int *vk_bad, int *gles_bad, int *max_err, double *sum_err) {
    AImage *aimg = NULL;
    int fence_fd = -1;
    media_status_t st = AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE;
    for (int t = 0; t < 60 && st == AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE; t++) {
        st = AImageReader_acquireNextImageAsync(sc->reader, &aimg, &fence_fd);
        if (st == AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE) usleep(10000);
    }
    if (st != AMEDIA_OK || !aimg) {
        printf("  [WSI FAIL] AImageReader_acquireNextImageAsync failed: %d\n", st);
        *gles_bad += nchecks;
        return 1;
    }
    if (fence_fd >= 0) {
        struct pollfd pfd = { .fd = fence_fd, .events = POLLIN };
        int pr = poll(&pfd, 1, 3000);
        if (pr <= 0) printf("  [WSI WARN] acquire fence poll returned %d\n", pr);
        close(fence_fd);
    }
    AHardwareBuffer *ahb = NULL;
    uint64_t ahb_id = 0;
    AImage_getHardwareBuffer(aimg, &ahb);
    if (ahb && pfn_ahb_get_id) pfn_ahb_get_id(ahb, &ahb_id);

    int f_vk_bad = 0, f_gles_bad = 0;
    if (do_vk_readback && sc->supports_transfer_src) {
        // Already verified before present when requested
    }
    if (ahb) {
        gles_check_samples(gles, ahb, (int)sc->height, checks, nchecks, &f_gles_bad, max_err, sum_err, 1);
    } else {
        f_gles_bad = nchecks;
    }
    *gles_bad += f_gles_bad;
    AImage_deleteAsync(aimg, -1);

    if (g_num_frames < MAX_FRAMES) {
        int idx_f = g_num_frames++;
        g_frames[idx_f] = (FrameRecord){
            .seq = (uint32_t)(idx_f + 1),
            .img_idx = img_idx,
            .ahb_id = ahb_id,
            .acquire_fence_valid = (fence_fd >= 0),
            .vk_bad = f_vk_bad,
            .gles_bad = f_gles_bad,
            .submit_ms = submit_ms,
            .present_ms = present_ms,
        };
    }
    return f_gles_bad != 0;
}

static void record_test(const char *name, int vk_bad, int gles_bad, int max_err, double sum_err, int total) {
    int pass = (vk_bad == 0 && gles_bad == 0);
    printf("[%s] %-28s vk_bad=%d gles_bad=%d max_err=%d mean_err=%.2f (samples=%d)\n",
           pass ? "PASS" : "FAIL", name, vk_bad, gles_bad, max_err,
           total > 0 ? sum_err / total : 0.0, total);
    if (g_num_results < MAX_TESTS) {
        g_results[g_num_results++] = (TestResult){
            .name = name, .passed = pass, .vk_bad = vk_bad, .gles_bad = gles_bad,
            .max_err = max_err, .mean_err = total > 0 ? sum_err / total : 0.0, .total_samples = total,
        };
    }
}

// Helper: present one pattern frame (optionally with a second LOAD_OP_LOAD pass and/or VK pre-present readback)
static int run_pattern_frame(VkCtx *v, SwapchainBundle *sc, GlesCtx *gles,
                             PushConstants pc1, int has_pass2, PushConstants pc2,
                             VkRect2D scissor2, int blend2,
                             const SampleCheck *checks, int nchecks, int check_vk,
                             int *vk_bad, int *gles_bad, int *max_err, double *sum_err) {
    uint32_t idx = 0;
    if (v->vkAcquireNextImageKHR(v->device, sc->chain, 3000000000ULL, sc->avail, VK_NULL_HANDLE, &idx) != VK_SUCCESS)
        return 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkCommandBufferAllocateInfo cai = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = v->pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1,
    };
    v->vkAllocateCommandBuffers(v->device, &cai, &cmd);
    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    v->vkBeginCommandBuffer(cmd, &bi);

    VkClearValue cv = { .color = { .float32 = {0, 0, 0, 1} } };
    VkRenderPassBeginInfo rpbi = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = sc->rp_clear, .framebuffer = sc->fbs_clear[idx],
        .renderArea = { {0, 0}, {sc->width, sc->height} },
        .clearValueCount = 1, .pClearValues = &cv,
    };
    v->vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp = { 0, 0, (float)sc->width, (float)sc->height, 0, 1 };
    VkRect2D full_sc = { {0, 0}, {sc->width, sc->height} };
    v->vkCmdSetViewport(cmd, 0, 1, &vp);
    v->vkCmdSetScissor(cmd, 0, 1, &full_sc);
    v->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, sc->pipe_pat);
    v->vkCmdPushConstants(cmd, v->pat_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc1), &pc1);
    v->vkCmdDraw(cmd, 4, 1, 0, 0);
    v->vkCmdEndRenderPass(cmd);

    if (has_pass2) {
        record_barrier(v, cmd, sc->images[idx],
                       VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                       VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                       VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        VkRenderPassBeginInfo rpbi2 = {
            .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
            .renderPass = sc->rp_load, .framebuffer = sc->fbs_load[idx],
            .renderArea = { {0, 0}, {sc->width, sc->height} },
        };
        v->vkCmdBeginRenderPass(cmd, &rpbi2, VK_SUBPASS_CONTENTS_INLINE);
        v->vkCmdSetViewport(cmd, 0, 1, &vp);
        v->vkCmdSetScissor(cmd, 0, 1, &scissor2);
        v->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, blend2 ? sc->pipe_blend : sc->pipe_pat);
        v->vkCmdPushConstants(cmd, v->pat_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc2), &pc2);
        v->vkCmdDraw(cmd, 4, 1, 0, 0);
        v->vkCmdEndRenderPass(cmd);
    }

    if (check_vk && sc->supports_transfer_src) {
        record_barrier(v, cmd, sc->images[idx],
                       VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        v->vkEndCommandBuffer(cmd);
        VkPipelineStageFlags ws = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo si = {
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .waitSemaphoreCount = 1, .pWaitSemaphores = &sc->avail, .pWaitDstStageMask = &ws,
            .commandBufferCount = 1, .pCommandBuffers = &cmd,
        };
        v->vkQueueSubmit(v->queue, 1, &si, VK_NULL_HANDLE);
        v->vkDeviceWaitIdle(v->device);
        v->vkFreeCommandBuffers(v->device, v->pool, 1, &cmd);

        vk_readback_samples(v, sc->images[idx], sc->format, checks, nchecks, vk_bad, max_err, sum_err, 1);

        // Transition to PRESENT_SRC_KHR and signal ready
        v->vkAllocateCommandBuffers(v->device, &cai, &cmd);
        v->vkBeginCommandBuffer(cmd, &bi);
        record_barrier(v, cmd, sc->images[idx],
                       VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                       VK_ACCESS_TRANSFER_READ_BIT, 0,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
        v->vkEndCommandBuffer(cmd);
        double t0 = now_ms();
        VkSubmitInfo si2 = {
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .commandBufferCount = 1, .pCommandBuffers = &cmd,
            .signalSemaphoreCount = 1, .pSignalSemaphores = &sc->ready,
        };
        v->vkQueueSubmit(v->queue, 1, &si2, VK_NULL_HANDLE);
        double t1 = now_ms();
        VkPresentInfoKHR pi = {
            .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
            .waitSemaphoreCount = 1, .pWaitSemaphores = &sc->ready,
            .swapchainCount = 1, .pSwapchains = &sc->chain, .pImageIndices = &idx,
        };
        v->vkQueuePresentKHR(v->queue, &pi);
        double t2 = now_ms();
        acquire_and_verify(v, sc, gles, idx, t1 - t0, t2 - t1, checks, nchecks, 0, vk_bad, gles_bad, max_err, sum_err);
        v->vkDeviceWaitIdle(v->device);
        v->vkFreeCommandBuffers(v->device, v->pool, 1, &cmd);
        return 0;
    }

    record_barrier(v, cmd, sc->images[idx],
                   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0,
                   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    v->vkEndCommandBuffer(cmd);
    double t0 = now_ms();
    VkPipelineStageFlags ws = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .waitSemaphoreCount = 1, .pWaitSemaphores = &sc->avail, .pWaitDstStageMask = &ws,
        .commandBufferCount = 1, .pCommandBuffers = &cmd,
        .signalSemaphoreCount = 1, .pSignalSemaphores = &sc->ready,
    };
    v->vkQueueSubmit(v->queue, 1, &si, VK_NULL_HANDLE);
    double t1 = now_ms();
    VkPresentInfoKHR pi = {
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .waitSemaphoreCount = 1, .pWaitSemaphores = &sc->ready,
        .swapchainCount = 1, .pSwapchains = &sc->chain, .pImageIndices = &idx,
    };
    v->vkQueuePresentKHR(v->queue, &pi);
    double t2 = now_ms();
    acquire_and_verify(v, sc, gles, idx, t1 - t0, t2 - t1, checks, nchecks, 0, vk_bad, gles_bad, max_err, sum_err);
    v->vkDeviceWaitIdle(v->device);
    v->vkFreeCommandBuffers(v->device, v->pool, 1, &cmd);
    return 0;
}

// Offscreen render-target memory reuse & CRC aliasing test (pure Vulkan readback)
static void test_rt_crc_aliasing(VkCtx *v) {
    const uint32_t W = 256, H = 256;
    VkImageCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .flags = VK_IMAGE_CREATE_ALIAS_BIT,
        .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM,
        .extent = { W, H, 1 }, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VkImage imgA = VK_NULL_HANDLE, imgB = VK_NULL_HANDLE;
    v->vkCreateImage(v->device, &ici, NULL, &imgA);
    v->vkCreateImage(v->device, &ici, NULL, &imgB);
    VkMemoryRequirements mr;
    v->vkGetImageMemoryRequirements(v->device, imgA, &mr);
    uint32_t mt = find_mem_type(v, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = mt };
    v->vkAllocateMemory(v->device, &mai, NULL, &mem);
    v->vkBindImageMemory(v->device, imgA, mem, 0);
    v->vkBindImageMemory(v->device, imgB, mem, 0);

    VkRenderPass rp = make_rp(v, VK_FORMAT_R8G8B8A8_UNORM, VK_ATTACHMENT_LOAD_OP_CLEAR,
                              VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkPipeline pipe = make_gfx_pipe(v, rp, v->pat_layout, v->pat_frag_mod, 0);
    VkImageView views[2];
    VkFramebuffer fbs[2];
    VkImage imgs[2] = { imgA, imgB };
    for (int i = 0; i < 2; i++) {
        VkImageViewCreateInfo ivci = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = imgs[i],
            .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM,
            .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
        };
        v->vkCreateImageView(v->device, &ivci, NULL, &views[i]);
        VkFramebufferCreateInfo fbci = {
            .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = rp,
            .attachmentCount = 1, .pAttachments = &views[i], .width = W, .height = H, .layers = 1,
        };
        v->vkCreateFramebuffer(v->device, &fbci, NULL, &fbs[i]);
    }

    // 1) Draw RED to imgA. 2) Draw GREEN to imgB (same memory!). 3) Draw RED to imgA again!
    // If imgA's CRC wasn't invalidated, hardware thinks imgA already has RED and skips tile writeback -> memory stays GREEN!
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkCommandBufferAllocateInfo cai = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = v->pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1,
    };
    v->vkAllocateCommandBuffers(v->device, &cai, &cmd);
    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    v->vkBeginCommandBuffer(cmd, &bi);

    float cols[3][4] = { {1, 0, 0, 1}, {0, 1, 0, 1}, {1, 0, 0, 1} };
    int target[3] = { 0, 1, 0 };
    VkViewport vp = { 0, 0, (float)W, (float)H, 0, 1 };
    VkRect2D sc = { {0, 0}, {W, H} };
    VkClearValue cv = { .color = { .float32 = {0, 0, 0, 1} } };
    for (int step = 0; step < 3; step++) {
        if (step > 0) {
            record_barrier(v, cmd, imgs[target[step]],
                           VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                           VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        }
        VkRenderPassBeginInfo rpbi = {
            .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp, .framebuffer = fbs[target[step]],
            .renderArea = sc, .clearValueCount = 1, .pClearValues = &cv,
        };
        v->vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
        v->vkCmdSetViewport(cmd, 0, 1, &vp);
        v->vkCmdSetScissor(cmd, 0, 1, &sc);
        v->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        PushConstants pc = { {-1, -1, 1, 1}, {cols[step][0], cols[step][1], cols[step][2], 1}, {(float)W, (float)H}, 0, 0 };
        v->vkCmdPushConstants(cmd, v->pat_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
        v->vkCmdDraw(cmd, 4, 1, 0, 0);
        v->vkCmdEndRenderPass(cmd);
    }
    v->vkEndCommandBuffer(cmd);
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd };
    v->vkQueueSubmit(v->queue, 1, &si, VK_NULL_HANDLE);
    v->vkDeviceWaitIdle(v->device);
    v->vkFreeCommandBuffers(v->device, v->pool, 1, &cmd);

    SampleCheck checks[4] = {
        {16, 16, 255, 0, 0, 255, 1}, {128, 128, 255, 0, 0, 255, 1},
        {240, 240, 255, 0, 0, 255, 1}, {64, 192, 255, 0, 0, 255, 1},
    };
    int vk_bad = 0, max_err = 0; double sum_err = 0;
    vk_readback_samples(v, imgA, VK_FORMAT_R8G8B8A8_UNORM, checks, 4, &vk_bad, &max_err, &sum_err, 1);
    record_test("rt_memory_reuse_crc_alias", vk_bad, 0, max_err, sum_err, 4);

    for (int i = 0; i < 2; i++) {
        v->vkDestroyFramebuffer(v->device, fbs[i], NULL);
        v->vkDestroyImageView(v->device, views[i], NULL);
    }
    v->vkDestroyPipeline(v->device, pipe, NULL);
    v->vkDestroyRenderPass(v->device, rp, NULL);
    v->vkDestroyImage(v->device, imgA, NULL);
    v->vkDestroyImage(v->device, imgB, NULL);
    v->vkFreeMemory(v->device, mem, NULL);
}

// Offscreen sRGB vs UNORM + sample-after-render into swapchain
static void test_srgb_and_sample_after_render(VkCtx *v, SwapchainBundle *sc, GlesCtx *gles) {
    const uint32_t W = 256, H = 256;
    VkFormat fmts[2] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB };
    const char *names[2] = { "offscreen_unorm_render", "offscreen_srgb_render" };
    // Linear (0.5, 0.25, 0.75, 1.0): UNORM -> (128, 64, 191, 255), sRGB -> (188, 137, 225, 255)
    uint8_t exp[2][4] = { {128, 64, 191, 255}, {188, 137, 225, 255} };

    for (int f = 0; f < 2; f++) {
        VkImageCreateInfo ici = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = fmts[f],
            .extent = { W, H, 1 }, .mipLevels = 1, .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };
        VkImage img = VK_NULL_HANDLE;
        v->vkCreateImage(v->device, &ici, NULL, &img);
        VkMemoryRequirements mr;
        v->vkGetImageMemoryRequirements(v->device, img, &mr);
        uint32_t mt = find_mem_type(v, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VkDeviceMemory mem = VK_NULL_HANDLE;
        VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = mt };
        v->vkAllocateMemory(v->device, &mai, NULL, &mem);
        v->vkBindImageMemory(v->device, img, mem, 0);

        VkRenderPass rp = make_rp(v, fmts[f], VK_ATTACHMENT_LOAD_OP_CLEAR,
                                  VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkPipeline pipe = make_gfx_pipe(v, rp, v->pat_layout, v->pat_frag_mod, 0);
        VkImageViewCreateInfo ivci = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img,
            .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = fmts[f],
            .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
        };
        VkImageView view = VK_NULL_HANDLE;
        v->vkCreateImageView(v->device, &ivci, NULL, &view);
        VkFramebufferCreateInfo fbci = {
            .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = rp,
            .attachmentCount = 1, .pAttachments = &view, .width = W, .height = H, .layers = 1,
        };
        VkFramebuffer fb = VK_NULL_HANDLE;
        v->vkCreateFramebuffer(v->device, &fbci, NULL, &fb);

        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkCommandBufferAllocateInfo cai = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = v->pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1,
        };
        v->vkAllocateCommandBuffers(v->device, &cai, &cmd);
        VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
        v->vkBeginCommandBuffer(cmd, &bi);
        VkClearValue cv = { .color = { .float32 = {0, 0, 0, 1} } };
        VkRenderPassBeginInfo rpbi = {
            .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp, .framebuffer = fb,
            .renderArea = { {0, 0}, {W, H} }, .clearValueCount = 1, .pClearValues = &cv,
        };
        v->vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport vp = { 0, 0, (float)W, (float)H, 0, 1 };
        VkRect2D scr = { {0, 0}, {W, H} };
        v->vkCmdSetViewport(cmd, 0, 1, &vp);
        v->vkCmdSetScissor(cmd, 0, 1, &scr);
        v->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        PushConstants pc = { {-1, -1, 1, 1}, {0.5f, 0.25f, 0.75f, 1.0f}, {(float)W, (float)H}, 0, 0 };
        v->vkCmdPushConstants(cmd, v->pat_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
        v->vkCmdDraw(cmd, 4, 1, 0, 0);
        v->vkCmdEndRenderPass(cmd);
        v->vkEndCommandBuffer(cmd);
        VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd };
        v->vkQueueSubmit(v->queue, 1, &si, VK_NULL_HANDLE);
        v->vkDeviceWaitIdle(v->device);
        v->vkFreeCommandBuffers(v->device, v->pool, 1, &cmd);

        SampleCheck checks[2] = {
            {64, 64, exp[f][0], exp[f][1], exp[f][2], exp[f][3], 2},
            {192, 192, exp[f][0], exp[f][1], exp[f][2], exp[f][3], 2},
        };
        int vk_bad = 0, max_err = 0; double sum_err = 0;
        vk_readback_samples(v, img, fmts[f], checks, 2, &vk_bad, &max_err, &sum_err, 1);
        record_test(names[f], vk_bad, 0, max_err, sum_err, 2);

        // For UNORM, also sample into swapchain and verify via Android GLES!
        if (f == 0) {
            VkDescriptorSet ds = VK_NULL_HANDLE;
            VkDescriptorSetAllocateInfo dsai = {
                .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                .descriptorPool = v->desc_pool, .descriptorSetCount = 1, .pSetLayouts = &v->samp_dsl,
            };
            v->vkAllocateDescriptorSets(v->device, &dsai, &ds);
            VkDescriptorImageInfo dii = { .sampler = v->sampler, .imageView = view, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
            VkWriteDescriptorSet wds = {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0,
                .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &dii,
            };
            v->vkUpdateDescriptorSets(v->device, 1, &wds, 0, NULL);

            uint32_t idx = 0;
            v->vkAcquireNextImageKHR(v->device, sc->chain, 3000000000ULL, sc->avail, VK_NULL_HANDLE, &idx);
            v->vkAllocateCommandBuffers(v->device, &cai, &cmd);
            v->vkBeginCommandBuffer(cmd, &bi);
            record_barrier(v, cmd, img,
                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                           VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            VkRenderPassBeginInfo rpbi2 = {
                .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                .renderPass = sc->rp_clear, .framebuffer = sc->fbs_clear[idx],
                .renderArea = { {0, 0}, {sc->width, sc->height} },
                .clearValueCount = 1, .pClearValues = &cv,
            };
            v->vkCmdBeginRenderPass(cmd, &rpbi2, VK_SUBPASS_CONTENTS_INLINE);
            VkViewport vp2 = { 0, 0, (float)sc->width, (float)sc->height, 0, 1 };
            VkRect2D scr2 = { {0, 0}, {sc->width, sc->height} };
            v->vkCmdSetViewport(cmd, 0, 1, &vp2);
            v->vkCmdSetScissor(cmd, 0, 1, &scr2);
            v->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, sc->pipe_samp);
            v->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, v->samp_layout, 0, 1, &ds, 0, NULL);
            PushConstants pc2 = { {-1, -1, 1, 1}, {0, 0, 0, 1}, {(float)sc->width, (float)sc->height}, 0, 0 };
            v->vkCmdPushConstants(cmd, v->samp_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc2), &pc2);
            v->vkCmdDraw(cmd, 4, 1, 0, 0);
            v->vkCmdEndRenderPass(cmd);
            record_barrier(v, cmd, sc->images[idx],
                           VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                           VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0,
                           VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
            v->vkEndCommandBuffer(cmd);
            VkPipelineStageFlags ws = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            VkSubmitInfo si2 = {
                .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                .waitSemaphoreCount = 1, .pWaitSemaphores = &sc->avail, .pWaitDstStageMask = &ws,
                .commandBufferCount = 1, .pCommandBuffers = &cmd,
                .signalSemaphoreCount = 1, .pSignalSemaphores = &sc->ready,
            };
            v->vkQueueSubmit(v->queue, 1, &si2, VK_NULL_HANDLE);
            VkPresentInfoKHR pi = {
                .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                .waitSemaphoreCount = 1, .pWaitSemaphores = &sc->ready,
                .swapchainCount = 1, .pSwapchains = &sc->chain, .pImageIndices = &idx,
            };
            v->vkQueuePresentKHR(v->queue, &pi);

            SampleCheck sc_checks[3] = {
                {32, 32, 128, 64, 191, 255, 2},
                {(int)sc->width / 2, (int)sc->height / 2, 128, 64, 191, 255, 2},
                {(int)sc->width - 32, (int)sc->height - 32, 128, 64, 191, 255, 2},
            };
            int s_vk = 0, s_gl = 0, s_mx = 0; double s_sum = 0;
            acquire_and_verify(v, sc, gles, idx, 0, 0, sc_checks, 3, 0, &s_vk, &s_gl, &s_mx, &s_sum);
            v->vkDeviceWaitIdle(v->device);
            v->vkFreeCommandBuffers(v->device, v->pool, 1, &cmd);
            record_test("sample_after_render_to_wsi", s_vk, s_gl, s_mx, s_sum, 3);
        }

        v->vkDestroyFramebuffer(v->device, fb, NULL);
        v->vkDestroyImageView(v->device, view, NULL);
        v->vkDestroyPipeline(v->device, pipe, NULL);
        v->vkDestroyRenderPass(v->device, rp, NULL);
        v->vkDestroyImage(v->device, img, NULL);
        v->vkFreeMemory(v->device, mem, NULL);
    }
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <vulkan_loader_so> <expected_driver_id> [out_dir]\n", argv[0]);
        return 2;
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    const char *out_dir = argc >= 4 ? argv[3] : NULL;
    pfn_ahb_get_id = (PFN_AHB_getId)dlsym(RTLD_DEFAULT, "AHardwareBuffer_getId");

    void *loader = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!loader) { fprintf(stderr, "dlopen: %s\n", dlerror()); return 1; }
    VkCtx v = {0};
    v.get_inst = (PFN_vkGetInstanceProcAddr)dlsym(loader, "vkGetInstanceProcAddr");
    if (!v.get_inst) return 1;
    v.vkCreateInstance = (PFN_vkCreateInstance)v.get_inst(NULL, "vkCreateInstance");
    const char *iexts[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME };
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 };
    VkInstanceCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app,
        .enabledExtensionCount = 2, .ppEnabledExtensionNames = iexts,
    };
    if (v.vkCreateInstance(&ici, NULL, &v.instance) != VK_SUCCESS) return 1;

#define LI(n) v.n = (PFN_##n)v.get_inst(v.instance, #n)
    LI(vkDestroyInstance); LI(vkEnumeratePhysicalDevices); LI(vkGetPhysicalDeviceProperties2);
    LI(vkGetPhysicalDeviceMemoryProperties); LI(vkGetPhysicalDeviceQueueFamilyProperties);
    LI(vkGetPhysicalDeviceSurfaceSupportKHR); LI(vkGetPhysicalDeviceSurfaceCapabilitiesKHR);
    LI(vkGetPhysicalDeviceSurfaceFormatsKHR); LI(vkCreateAndroidSurfaceKHR);
    LI(vkDestroySurfaceKHR); LI(vkCreateDevice);
    v.get_dev = (PFN_vkGetDeviceProcAddr)v.get_inst(v.instance, "vkGetDeviceProcAddr");
#undef LI

    uint32_t pc = 1;
    if (v.vkEnumeratePhysicalDevices(v.instance, &pc, &v.phys) != VK_SUCCESS || pc != 1) return 1;
    VkPhysicalDeviceDriverProperties dp = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES };
    VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &dp };
    v.vkGetPhysicalDeviceProperties2(v.phys, &p2);
    printf("Device: %s | Driver ID %u | %s | API %u.%u.%u\n",
           p2.properties.deviceName, dp.driverID, dp.driverInfo,
           VK_VERSION_MAJOR(p2.properties.apiVersion),
           VK_VERSION_MINOR(p2.properties.apiVersion),
           VK_VERSION_PATCH(p2.properties.apiVersion));
    if (dp.driverID != strtoul(argv[2], NULL, 10)) {
        fprintf(stderr, "Driver ID mismatch: got %u, expected %s\n", dp.driverID, argv[2]);
        return 1;
    }
    v.vkGetPhysicalDeviceMemoryProperties(v.phys, &v.mem_props);

    uint32_t qfc = 0;
    v.vkGetPhysicalDeviceQueueFamilyProperties(v.phys, &qfc, NULL);
    VkQueueFamilyProperties *qfp = calloc(qfc, sizeof(*qfp));
    v.vkGetPhysicalDeviceQueueFamilyProperties(v.phys, &qfc, qfp);
    for (uint32_t i = 0; i < qfc; i++) {
        if (qfp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { v.qfamily = i; break; }
    }
    free(qfp);

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = v.qfamily, .queueCount = 1, .pQueuePriorities = &prio,
    };
    const char *dexts[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    VkDeviceCreateInfo dci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci,
        .enabledExtensionCount = 1, .ppEnabledExtensionNames = dexts,
    };
    if (v.vkCreateDevice(v.phys, &dci, NULL, &v.device) != VK_SUCCESS) return 1;

#define LD(n) v.n = (PFN_##n)v.get_dev(v.device, #n)
    LD(vkDestroyDevice); LD(vkGetDeviceQueue); LD(vkCreateSwapchainKHR); LD(vkDestroySwapchainKHR);
    LD(vkGetSwapchainImagesKHR); LD(vkAcquireNextImageKHR); LD(vkQueuePresentKHR);
    LD(vkCreateCommandPool); LD(vkDestroyCommandPool); LD(vkAllocateCommandBuffers);
    LD(vkFreeCommandBuffers); LD(vkResetCommandBuffer); LD(vkBeginCommandBuffer); LD(vkEndCommandBuffer);
    LD(vkCmdPipelineBarrier); LD(vkCmdClearColorImage); LD(vkCmdBeginRenderPass); LD(vkCmdEndRenderPass);
    LD(vkCmdBindPipeline); LD(vkCmdBindDescriptorSets); LD(vkCmdPushConstants); LD(vkCmdSetViewport);
    LD(vkCmdSetScissor); LD(vkCmdDraw); LD(vkCmdCopyImageToBuffer);
    LD(vkCreateSemaphore); LD(vkDestroySemaphore); LD(vkCreateFence); LD(vkDestroyFence);
    LD(vkWaitForFences); LD(vkResetFences); LD(vkQueueSubmit); LD(vkDeviceWaitIdle);
    LD(vkCreateImage); LD(vkDestroyImage); LD(vkGetImageMemoryRequirements); LD(vkBindImageMemory);
    LD(vkCreateImageView); LD(vkDestroyImageView); LD(vkCreateBuffer); LD(vkDestroyBuffer);
    LD(vkGetBufferMemoryRequirements); LD(vkBindBufferMemory); LD(vkAllocateMemory); LD(vkFreeMemory);
    LD(vkMapMemory); LD(vkUnmapMemory); LD(vkInvalidateMappedMemoryRanges);
    LD(vkCreateRenderPass); LD(vkDestroyRenderPass); LD(vkCreateFramebuffer); LD(vkDestroyFramebuffer);
    LD(vkCreateShaderModule); LD(vkDestroyShaderModule); LD(vkCreatePipelineLayout); LD(vkDestroyPipelineLayout);
    LD(vkCreateGraphicsPipelines); LD(vkDestroyPipeline);
    LD(vkCreateDescriptorSetLayout); LD(vkDestroyDescriptorSetLayout);
    LD(vkCreateDescriptorPool); LD(vkDestroyDescriptorPool);
    LD(vkAllocateDescriptorSets); LD(vkUpdateDescriptorSets);
    LD(vkCreateSampler); LD(vkDestroySampler);
#undef LD

    v.vkGetDeviceQueue(v.device, v.qfamily, 0, &v.queue);
    VkCommandPoolCreateInfo cpci = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = v.qfamily,
    };
    v.vkCreateCommandPool(v.device, &cpci, NULL, &v.pool);

    v.vert_mod = make_shader(&v, kQuadVertSpv, sizeof(kQuadVertSpv));
    v.pat_frag_mod = make_shader(&v, kPatternFragSpv, sizeof(kPatternFragSpv));
    v.samp_frag_mod = make_shader(&v, kSampleFragSpv, sizeof(kSampleFragSpv));

    VkPushConstantRange pcr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PushConstants) };
    VkPipelineLayoutCreateInfo plci = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr,
    };
    v.vkCreatePipelineLayout(v.device, &plci, NULL, &v.pat_layout);

    VkDescriptorSetLayoutBinding dslb = {
        .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
    };
    VkDescriptorSetLayoutCreateInfo dslci = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 1, .pBindings = &dslb,
    };
    v.vkCreateDescriptorSetLayout(v.device, &dslci, NULL, &v.samp_dsl);
    plci.setLayoutCount = 1; plci.pSetLayouts = &v.samp_dsl;
    v.vkCreatePipelineLayout(v.device, &plci, NULL, &v.samp_layout);

    VkDescriptorPoolSize dps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8 };
    VkDescriptorPoolCreateInfo dpci = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 8, .poolSizeCount = 1, .pPoolSizes = &dps,
    };
    v.vkCreateDescriptorPool(v.device, &dpci, NULL, &v.desc_pool);
    VkSamplerCreateInfo smpci = {
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_NEAREST, .minFilter = VK_FILTER_NEAREST,
    };
    v.vkCreateSampler(v.device, &smpci, NULL, &v.sampler);

    GlesCtx gles;
    if (gles_init(&gles) != 0) { fprintf(stderr, "GLES init failed\n"); return 1; }

    SwapchainBundle sc;
    if (swapchain_create(&v, &sc, 1170, 2532) != 0) { fprintf(stderr, "Swapchain 3x create failed\n"); return 1; }
    printf("Swapchain 1170x2532 created: %u images, format=%u, transfer_src=%d\n",
           sc.img_count, sc.format, sc.supports_transfer_src);

    // 1. Alternating solid colors across 12 frames (full swapchain reuse)
    {
        const uint8_t palette[12][4] = {
            {255,0,0,255}, {0,255,0,255}, {0,0,255,255}, {0,0,0,255},
            {255,255,255,255}, {128,64,192,128}, {0,255,255,255}, {255,0,255,255},
            {255,255,0,255}, {128,128,128,255}, {64,0,0,255}, {255,128,0,255},
        };
        int vk_bad = 0, gles_bad = 0, max_err = 0; double sum_err = 0;
        for (int f = 0; f < 12; f++) {
            PushConstants pc = { {-1,-1,1,1}, {palette[f][0]/255.f, palette[f][1]/255.f, palette[f][2]/255.f, palette[f][3]/255.f},
                                 {(float)sc.width, (float)sc.height}, 0, 0 };
            SampleCheck c[5] = {
                {16, 16, palette[f][0], palette[f][1], palette[f][2], palette[f][3], 1},
                {585, 1266, palette[f][0], palette[f][1], palette[f][2], palette[f][3], 1},
                {1150, 2510, palette[f][0], palette[f][1], palette[f][2], palette[f][3], 1},
                {1150, 16, palette[f][0], palette[f][1], palette[f][2], palette[f][3], 1},
                {16, 2510, palette[f][0], palette[f][1], palette[f][2], palette[f][3], 1},
            };
            run_pattern_frame(&v, &sc, &gles, pc, 0, pc, (VkRect2D){{0,0},{0,0}}, 0, c, 5, (f < 2),
                              &vk_bad, &gles_bad, &max_err, &sum_err);
        }
        record_test("solid_multiframe_12", vk_bad, gles_bad, max_err, sum_err, 60);
    }

    // 2. Checkerboard 32x32
    {
        PushConstants pc = { {-1,-1,1,1}, {0.9f, 0.2f, 0.5f, 1.0f}, {(float)sc.width, (float)sc.height}, 1, 0 };
        SampleCheck c[8];
        int pts[8][2] = {{16,16},{48,16},{16,48},{48,48},{592,1264},{624,1264},{1136,2480},{1104,2480}};
        for (int i = 0; i < 8; i++) {
            int odd = ((pts[i][0]/32 + pts[i][1]/32) & 1) != 0;
            c[i] = (SampleCheck){ pts[i][0], pts[i][1],
                odd ? 230 : 26, odd ? 51 : 51, odd ? 128 : 77, 255, 2 };
        }
        int vk_bad = 0, gles_bad = 0, max_err = 0; double sum_err = 0;
        run_pattern_frame(&v, &sc, &gles, pc, 0, pc, (VkRect2D){{0,0},{0,0}}, 0, c, 8, 1,
                          &vk_bad, &gles_bad, &max_err, &sum_err);
        record_test("checkerboard_32", vk_bad, gles_bad, max_err, sum_err, 8);
    }

    // 3. RGB + Alpha gradient
    {
        PushConstants pc = { {-1,-1,1,1}, {0,0,0,1}, {(float)sc.width, (float)sc.height}, 2, 0 };
        SampleCheck c[6];
        int pts[6][2] = {{100,200},{585,1266},{1000,2200},{200,2000},{900,400},{585,100}};
        for (int i = 0; i < 6; i++) {
            float gx = (pts[i][0] + 0.5f) / sc.width;
            float gy = (pts[i][1] + 0.5f) / sc.height;
            c[i] = (SampleCheck){ pts[i][0], pts[i][1],
                (uint8_t)lroundf(gx * 255.f), (uint8_t)lroundf(gy * 255.f),
                (uint8_t)lroundf((1.f - gx) * 255.f), (uint8_t)lroundf((0.25f + 0.75f * gy) * 255.f), 2 };
        }
        int vk_bad = 0, gles_bad = 0, max_err = 0; double sum_err = 0;
        run_pattern_frame(&v, &sc, &gles, pc, 0, pc, (VkRect2D){{0,0},{0,0}}, 0, c, 6, 1,
                          &vk_bad, &gles_bad, &max_err, &sum_err);
        record_test("gradient_rgba", vk_bad, gles_bad, max_err, sum_err, 6);
    }

    // 4. Moving rectangle across 10 frames (swapchain reuse & stale-frame check)
    {
        int vk_bad = 0, gles_bad = 0, max_err = 0; double sum_err = 0;
        for (int f = 0; f < 10; f++) {
            // Pass 1: dark blue background; Pass 2: bright yellow rect at x-band f
            PushConstants bg = { {-1,-1,1,1}, {0.05f, 0.1f, 0.3f, 1.0f}, {(float)sc.width, (float)sc.height}, 0, 0 };
            int rx0 = 50 + f * 90;
            int ry0 = 200 + f * 180;
            VkRect2D rect_sc = { {rx0, ry0}, {160, 160} };
            PushConstants fg = { {-1,-1,1,1}, {1.0f, 0.9f, 0.1f, 1.0f}, {(float)sc.width, (float)sc.height}, 0, 0 };
            int prev_x = (f > 0) ? (50 + (f - 1) * 90 + 10) : 10;
            int prev_y = (f > 0) ? (200 + (f - 1) * 180 + 10) : 10;
            SampleCheck c[3] = {
                { rx0 + 80, ry0 + 80, 255, 230, 26, 255, 2 },       // inside current rect
                { prev_x, prev_y, 13, 26, 77, 255, 2 },             // previous rect must be cleared!
                { 10, 10, 13, 26, 77, 255, 2 },                     // untouched corner
            };
            run_pattern_frame(&v, &sc, &gles, bg, 1, fg, rect_sc, 0, c, 3, 0,
                              &vk_bad, &gles_bad, &max_err, &sum_err);
        }
        record_test("moving_rects_10_reuse", vk_bad, gles_bad, max_err, sum_err, 30);
    }

    // 5. Partial framebuffer update (LOAD_OP_LOAD + scissor preservation)
    {
        PushConstants bg = { {-1,-1,1,1}, {0.0f, 0.3f, 0.8f, 1.0f}, {(float)sc.width, (float)sc.height}, 0, 0 };
        PushConstants fg = { {-1,-1,1,1}, {0.2f, 0.9f, 0.2f, 1.0f}, {(float)sc.width, (float)sc.height}, 0, 0 };
        VkRect2D part = { {300, 600}, {500, 800} };
        SampleCheck c[5] = {
            { 550, 1000, 51, 230, 51, 255, 2 },  // inside updated region
            { 100, 100, 0, 77, 204, 255, 2 },    // outside top-left
            { 1000, 100, 0, 77, 204, 255, 2 },   // outside top-right
            { 100, 2200, 0, 77, 204, 255, 2 },   // outside bottom-left
            { 1000, 2200, 0, 77, 204, 255, 2 },  // outside bottom-right
        };
        int vk_bad = 0, gles_bad = 0, max_err = 0; double sum_err = 0;
        run_pattern_frame(&v, &sc, &gles, bg, 1, fg, part, 0, c, 5, 1,
                          &vk_bad, &gles_bad, &max_err, &sum_err);
        record_test("partial_update_load_op", vk_bad, gles_bad, max_err, sum_err, 5);
    }

    // 6. Alpha blending overlay (SRC_ALPHA, ONE_MINUS_SRC_ALPHA)
    {
        // Background: (40, 40, 40, 255) -> (0.1569, 0.1569, 0.1569, 1.0)
        // Overlay: (255, 128, 0, 128) -> alpha=0.502 => dst = 0.502*(255,128,0) + 0.498*(40,40,40) = (148, 84, 20, 255)
        PushConstants bg = { {-1,-1,1,1}, {40/255.f, 40/255.f, 40/255.f, 1.0f}, {(float)sc.width, (float)sc.height}, 0, 0 };
        PushConstants ov = { {-1,-1,1,1}, {1.0f, 128/255.f, 0.0f, 128/255.f}, {(float)sc.width, (float)sc.height}, 0, 0 };
        VkRect2D part = { {200, 400}, {700, 1200} };
        SampleCheck c[4] = {
            { 500, 800, 148, 84, 20, 255, 2 },
            { 250, 450, 148, 84, 20, 255, 2 },
            { 50, 50, 40, 40, 40, 255, 2 },
            { 1100, 2400, 40, 40, 40, 255, 2 },
        };
        int vk_bad = 0, gles_bad = 0, max_err = 0; double sum_err = 0;
        run_pattern_frame(&v, &sc, &gles, bg, 1, ov, part, 1, c, 4, 1,
                          &vk_bad, &gles_bad, &max_err, &sum_err);
        record_test("alpha_blend_overlay", vk_bad, gles_bad, max_err, sum_err, 4);
    }

    // 7 & 8. sRGB vs UNORM + sample-after-render into swapchain
    test_srgb_and_sample_after_render(&v, &sc, &gles);

    // 9. Render-target memory reuse & CRC aliasing
    test_rt_crc_aliasing(&v);

    // 10. Surface destruction & recreation at 2x (780x1688)
    swapchain_destroy(&v, &sc);
    if (swapchain_create(&v, &sc, 780, 1688) != 0) {
        record_test("surface_recreate_2x", 1, 1, 255, 255, 1);
    } else {
        int vk_bad = 0, gles_bad = 0, max_err = 0; double sum_err = 0;
        const uint8_t c4[4][4] = {{255,64,128,255},{64,255,128,255},{128,64,255,255},{240,240,240,255}};
        for (int f = 0; f < 4; f++) {
            PushConstants pc = { {-1,-1,1,1}, {c4[f][0]/255.f, c4[f][1]/255.f, c4[f][2]/255.f, 1.0f},
                                 {(float)sc.width, (float)sc.height}, 0, 0 };
            SampleCheck c[3] = {
                {16, 16, c4[f][0], c4[f][1], c4[f][2], 255, 1},
                {390, 844, c4[f][0], c4[f][1], c4[f][2], 255, 1},
                {760, 1670, c4[f][0], c4[f][1], c4[f][2], 255, 1},
            };
            run_pattern_frame(&v, &sc, &gles, pc, 0, pc, (VkRect2D){{0,0},{0,0}}, 0, c, 3, 0,
                              &vk_bad, &gles_bad, &max_err, &sum_err);
        }
        record_test("surface_recreate_2x_780x1688", vk_bad, gles_bad, max_err, sum_err, 12);
    }

    // 11. Odd width stride alignment (1171x2532)
    swapchain_destroy(&v, &sc);
    if (swapchain_create(&v, &sc, 1171, 2532) != 0) {
        record_test("odd_width_1171x2532", 1, 1, 255, 255, 1);
    } else {
        PushConstants pc = { {-1,-1,1,1}, {0.8f, 0.3f, 0.6f, 1.0f}, {(float)sc.width, (float)sc.height}, 1, 0 };
        SampleCheck c[4] = {
            {16, 16, 26, 51, 77, 255, 2},
            {48, 16, 204, 77, 153, 255, 2},
            {1160, 2510, ((1160/32 + 2510/32) & 1) ? 204 : 26,
                         ((1160/32 + 2510/32) & 1) ? 77 : 51,
                         ((1160/32 + 2510/32) & 1) ? 153 : 77, 255, 2},
            {1170, 16, ((1170/32 + 16/32) & 1) ? 204 : 26,
                       ((1170/32 + 16/32) & 1) ? 77 : 51,
                       ((1170/32 + 16/32) & 1) ? 153 : 77, 255, 2},
        };
        int vk_bad = 0, gles_bad = 0, max_err = 0; double sum_err = 0;
        run_pattern_frame(&v, &sc, &gles, pc, 0, pc, (VkRect2D){{0,0},{0,0}}, 0, c, 4, 1,
                          &vk_bad, &gles_bad, &max_err, &sum_err);
        record_test("odd_width_1171x2532", vk_bad, gles_bad, max_err, sum_err, 4);
    }

    // Write JSON reports if requested
    if (out_dir) {
        char path[512];
        snprintf(path, sizeof(path), "%s/pixel-errors.json", out_dir);
        FILE *fp = fopen(path, "w");
        if (fp) {
            fprintf(fp, "{\n  \"driver\": \"%s\",\n  \"driverId\": %u,\n  \"tests\": [\n", dp.driverInfo, dp.driverID);
            for (int i = 0; i < g_num_results; i++) {
                fprintf(fp, "    {\"name\": \"%s\", \"passed\": %s, \"vkBad\": %d, \"glesBad\": %d, \"maxErr\": %d, \"meanErr\": %.3f, \"samples\": %d}%s\n",
                        g_results[i].name, g_results[i].passed ? "true" : "false",
                        g_results[i].vk_bad, g_results[i].gles_bad, g_results[i].max_err,
                        g_results[i].mean_err, g_results[i].total_samples,
                        i + 1 < g_num_results ? "," : "");
            }
            fprintf(fp, "  ]\n}\n");
            fclose(fp);
        }
        snprintf(path, sizeof(path), "%s/frame-sequence.json", out_dir);
        fp = fopen(path, "w");
        if (fp) {
            fprintf(fp, "[\n");
            for (int i = 0; i < g_num_frames; i++) {
                fprintf(fp, "  {\"seq\": %u, \"imgIdx\": %u, \"ahbId\": %llu, \"fence\": %d, \"vkBad\": %d, \"glesBad\": %d, \"submitMs\": %.3f, \"presentMs\": %.3f}%s\n",
                        g_frames[i].seq, g_frames[i].img_idx, (unsigned long long)g_frames[i].ahb_id,
                        g_frames[i].acquire_fence_valid, g_frames[i].vk_bad, g_frames[i].gles_bad,
                        g_frames[i].submit_ms, g_frames[i].present_ms,
                        i + 1 < g_num_frames ? "," : "");
            }
            fprintf(fp, "]\n");
            fclose(fp);
        }
    }

    int any_fail = 0;
    for (int i = 0; i < g_num_results; i++) if (!g_results[i].passed) any_fail = 1;
    printf("=== Summary: %d tests, %s ===\n", g_num_results, any_fail ? "FAILURES DETECTED" : "ALL PASSED");

    swapchain_destroy(&v, &sc);
    gles_fini(&gles);
    v.vkDestroySampler(v.device, v.sampler, NULL);
    v.vkDestroyDescriptorPool(v.device, v.desc_pool, NULL);
    v.vkDestroyDescriptorSetLayout(v.device, v.samp_dsl, NULL);
    v.vkDestroyPipelineLayout(v.device, v.samp_layout, NULL);
    v.vkDestroyPipelineLayout(v.device, v.pat_layout, NULL);
    v.vkDestroyShaderModule(v.device, v.vert_mod, NULL);
    v.vkDestroyShaderModule(v.device, v.pat_frag_mod, NULL);
    v.vkDestroyShaderModule(v.device, v.samp_frag_mod, NULL);
    v.vkDestroyCommandPool(v.device, v.pool, NULL);
    v.vkDestroyDevice(v.device, NULL);
    v.vkDestroyInstance(v.instance, NULL);
    dlclose(loader);
    return any_fail;
}
