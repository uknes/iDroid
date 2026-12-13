// SPDX-License-Identifier: GPL-3.0-or-later
#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_ANDROID_KHR
#include <android/hardware_buffer.h>
#include <dlfcn.h>
#include <media/NdkImageReader.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <vulkan/vulkan.h>

#define LOAD(scope, name) PFN_##name name = (PFN_##name)get(scope, #name)
#define DEV(name) PFN_##name name = (PFN_##name)vkGetDeviceProcAddr(device, #name)
#define CHECK(expr) do { int32_t result = (expr); printf("%s: %d\n", #expr, result); \
    if (result != 0) return 1; } while (0)

int main(int argc, char **argv) {
    if (argc < 3 || argc > 4) return 2;
    setvbuf(stdout, NULL, _IONBF, 0);
    void *loader = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!loader) { fprintf(stderr, "%s\n", dlerror()); return 1; }
    PFN_vkGetInstanceProcAddr get = (PFN_vkGetInstanceProcAddr)dlsym(loader, "vkGetInstanceProcAddr");
    if (!get) return 1;
    LOAD(NULL, vkCreateInstance);
    if (!vkCreateInstance) return 1;
    const char *instance_extensions[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME };
    VkApplicationInfo app = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_2,
    };
    VkInstanceCreateInfo instance_info = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app,
        .enabledExtensionCount = 2, .ppEnabledExtensionNames = instance_extensions,
    };
    VkInstance instance;
    CHECK(vkCreateInstance(&instance_info, NULL, &instance));
    LOAD(instance, vkEnumeratePhysicalDevices);
    LOAD(instance, vkGetPhysicalDeviceProperties2);
    LOAD(instance, vkGetPhysicalDeviceQueueFamilyProperties);
    LOAD(instance, vkGetPhysicalDeviceSurfaceSupportKHR);
    LOAD(instance, vkGetPhysicalDeviceSurfaceCapabilitiesKHR);
    LOAD(instance, vkGetPhysicalDeviceSurfaceFormatsKHR);
    LOAD(instance, vkCreateAndroidSurfaceKHR);
    LOAD(instance, vkCreateDevice);
    LOAD(instance, vkGetDeviceProcAddr);
    LOAD(instance, vkDestroySurfaceKHR);
    LOAD(instance, vkDestroyInstance);
    VkPhysicalDevice physical;
    uint32_t count = 1;
    CHECK(vkEnumeratePhysicalDevices(instance, &count, &physical));
    if (count != 1) return 1;
    VkPhysicalDeviceDriverProperties driver = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES };
    VkPhysicalDeviceProperties2 props = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &driver };
    vkGetPhysicalDeviceProperties2(physical, &props);
    printf("Driver ID %u, %s\n", driver.driverID, driver.driverInfo);
    if (driver.driverID != strtoul(argv[2], NULL, 10)) return 1;

    // Matches iDroid's reader format and usage.
    uint64_t usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY;
    if (argc == 4) usage = strtoull(argv[3], NULL, 0);
    printf("Reader usage bits: 0x%llx\n", (unsigned long long)usage);
    AImageReader *reader;
    CHECK(AImageReader_newWithUsage(1170, 2532, AIMAGE_FORMAT_RGBA_8888, usage, 8, &reader));
    ANativeWindow *window;
    CHECK(AImageReader_getWindow(reader, &window));
    const VkAndroidSurfaceCreateInfoKHR surface_info = {
        .sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR, .window = window,
    };
    VkSurfaceKHR surface;
    CHECK(vkCreateAndroidSurfaceKHR(instance, &surface_info, NULL, &surface));
    uint32_t families = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &families, NULL);
    VkQueueFamilyProperties *queues = calloc(families, sizeof(*queues));
    if (!queues) return 1;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &families, queues);
    uint32_t family = 0;
    for (; family < families; family++) {
        VkBool32 present;
        CHECK(vkGetPhysicalDeviceSurfaceSupportKHR(physical, family, surface, &present));
        if (present && (queues[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) break;
    }
    free(queues);
    if (family == families) return 1;
    const float priority = 1.0f;
    const VkDeviceQueueCreateInfo queues_info = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = family,
        .queueCount = 1, .pQueuePriorities = &priority,
    };
    const char *device_extensions[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    const VkDeviceCreateInfo device_info = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &queues_info,
        .enabledExtensionCount = 1, .ppEnabledExtensionNames = device_extensions,
    };
    VkDevice device;
    CHECK(vkCreateDevice(physical, &device_info, NULL, &device));
    DEV(vkCreateSwapchainKHR);
    DEV(vkGetSwapchainImagesKHR);
    DEV(vkAcquireNextImageKHR);
    DEV(vkGetDeviceQueue);
    DEV(vkCreateCommandPool);
    DEV(vkAllocateCommandBuffers);
    DEV(vkBeginCommandBuffer);
    DEV(vkCmdPipelineBarrier);
    DEV(vkCmdClearColorImage);
    DEV(vkEndCommandBuffer);
    DEV(vkCreateSemaphore);
    DEV(vkQueueSubmit);
    DEV(vkQueuePresentKHR);
    DEV(vkDeviceWaitIdle);
    DEV(vkDestroySemaphore);
    DEV(vkDestroyCommandPool);
    DEV(vkDestroySwapchainKHR);
    DEV(vkDestroyDevice);

    VkSurfaceCapabilitiesKHR caps;
    CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface, &caps));
    printf("Surface image usage bits: 0x%x, %ux%u\n", caps.supportedUsageFlags,
           caps.currentExtent.width, caps.currentExtent.height);
    if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) return 1;
    uint32_t format_count = 0;
    CHECK(vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &format_count, NULL));
    VkSurfaceFormatKHR *formats = calloc(format_count, sizeof(*formats));
    if (!formats) return 1;
    CHECK(vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &format_count, formats));
    VkSurfaceFormatKHR format = {0};
    for (uint32_t i = 0; i < format_count; i++) {
        if (formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR &&
            (formats[i].format == VK_FORMAT_R8G8B8A8_UNORM || formats[i].format == VK_FORMAT_B8G8R8A8_UNORM)) {
            format = formats[i];
            break;
        }
    }
    free(formats);
    if (format.format == VK_FORMAT_UNDEFINED) return 1;
    const VkSwapchainCreateInfoKHR chain_info = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, .surface = surface,
        .minImageCount = caps.minImageCount, .imageFormat = format.format, .imageColorSpace = format.colorSpace,
        .imageExtent = caps.currentExtent, .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE, .preTransform = caps.currentTransform,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, .presentMode = VK_PRESENT_MODE_FIFO_KHR,
        .clipped = VK_TRUE,
    };
    VkSwapchainKHR chain;
    CHECK(vkCreateSwapchainKHR(device, &chain_info, NULL, &chain));
    count = 0;
    CHECK(vkGetSwapchainImagesKHR(device, chain, &count, NULL));
    VkImage *images = calloc(count, sizeof(*images));
    if (!images) return 1;
    CHECK(vkGetSwapchainImagesKHR(device, chain, &count, images));
    const VkSemaphoreCreateInfo semaphore_info = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VkSemaphore available, ready;
    CHECK(vkCreateSemaphore(device, &semaphore_info, NULL, &available));
    CHECK(vkCreateSemaphore(device, &semaphore_info, NULL, &ready));
    uint32_t index = 0;
    CHECK(vkAcquireNextImageKHR(device, chain, UINT64_C(3000000000), available, VK_NULL_HANDLE, &index));
    const VkImage image = images[index];
    free(images);
    const VkCommandPoolCreateInfo pool_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = family,
    };
    VkCommandPool pool;
    CHECK(vkCreateCommandPool(device, &pool_info, NULL, &pool));
    const VkCommandBufferAllocateInfo allocate = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1,
    };
    VkCommandBuffer command;
    CHECK(vkAllocateCommandBuffers(device, &allocate, &command));
    const VkCommandBufferBeginInfo begin = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    CHECK(vkBeginCommandBuffer(command, &begin));
    const VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkImageMemoryBarrier barrier = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .image = image, .subresourceRange = range,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    };
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, NULL, 0, NULL, 1, &barrier);
    const VkClearColorValue color = { .float32 = {1.0f, 0.25f, 0.5f, 1.0f} };
    vkCmdClearColorImage(command, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &color, 1, &range);
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = 0;
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                         0, 0, NULL, 0, NULL, 1, &barrier);
    CHECK(vkEndCommandBuffer(command));
    VkQueue queue;
    vkGetDeviceQueue(device, family, 0, &queue);
    const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    const VkSubmitInfo submit = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .waitSemaphoreCount = 1, .pWaitSemaphores = &available,
        .pWaitDstStageMask = &wait_stage, .commandBufferCount = 1, .pCommandBuffers = &command,
        .signalSemaphoreCount = 1, .pSignalSemaphores = &ready,
    };
    CHECK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
    const VkPresentInfoKHR present = {
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .waitSemaphoreCount = 1, .pWaitSemaphores = &ready,
        .swapchainCount = 1, .pSwapchains = &chain, .pImageIndices = &index,
    };
    CHECK(vkQueuePresentKHR(queue, &present));
    AImage *received = NULL;
    media_status_t status = AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE;
    for (int i = 0; i < 40 && status == AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE; i++) {
        status = AImageReader_acquireNextImage(reader, &received);
        if (status == AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE) {
            const struct timespec pause = { .tv_nsec = 50000000L };
            nanosleep(&pause, NULL);
        }
    }
    printf("AImageReader_acquireNextImage: %d\n", status);
    if (status != AMEDIA_OK) return 1;
    AHardwareBuffer *buffer;
    CHECK(AImage_getHardwareBuffer(received, &buffer));
    AHardwareBuffer_Desc desc;
    AHardwareBuffer_describe(buffer, &desc);
    printf("Received Android hardware buffer: %ux%u format %u\n", desc.width, desc.height, desc.format);
    AImage_delete(received);
    CHECK(vkDeviceWaitIdle(device));
    vkDestroySemaphore(device, ready, NULL);
    vkDestroySemaphore(device, available, NULL);
    vkDestroyCommandPool(device, pool, NULL);
    vkDestroySwapchainKHR(device, chain, NULL);
    vkDestroyDevice(device, NULL);
    vkDestroySurfaceKHR(instance, surface, NULL);
    AImageReader_delete(reader);
    vkDestroyInstance(instance, NULL);
    dlclose(loader);
    return 0;
}
