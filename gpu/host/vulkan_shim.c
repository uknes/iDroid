// SPDX-License-Identifier: GPL-3.0-or-later

// libidroid_vulkan.so: the Vulkan loader of a gpu-host given --driver DIR (gpu-host.cpp,
// use_driver), where the device's own driver is below metal2vulkan's floor (Adreno 740's
// Qualcomm driver has no shaderInt64) and DIR holds one that is not (Mesa's Turnip).
//
// Its soname is libvulkan.so.1, the first name metal2vulkan's runtime opens the loader by, so
// once gpu-host has loaded it (and the library's compile helpers have it preloaded, LD_PRELOAD)
// it is the loader the runtime finds. Its one function, vkGetInstanceProcAddr, opens at its first
// call the system's own loader through libadrenotools, which has that loader take the driver in
// IDROID_VULKAN_DRIVER_DIR (libvulkan_freedreno.so, or IDROID_VULKAN_DRIVER_NAME) in place of the
// vendor's, with its hooks from IDROID_VULKAN_HOOK_DIR (the package's native library directory),
// and hands every call to it. The system's loader stays the one that presents: Android's
// swapchain is the loader's, over the driver's VK_ANDROID_native_buffer. Where adrenotools opens
// nothing, the system's loader with the vendor's driver, as without --driver, unless
// IDROID_VULKAN_REQUIRE_DRIVER=1 asks for an explicit failure instead.
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <adrenotools/driver.h>
#include <vulkan/vulkan_core.h>

static PFN_vkGetInstanceProcAddr target;
static pthread_once_t once = PTHREAD_ONCE_INIT;

// A successful libadrenotools open alone is not proof of substitution: its hook
// can fall back to the system's driver. For the experimental PanVK path, require
// the loader to enumerate a Vulkan 1.2 device that actually identifies as PanVK.
// Keep the ordinary Turnip path unchanged.
static int is_panvk(PFN_vkGetInstanceProcAddr get) {
    PFN_vkCreateInstance create =
        (PFN_vkCreateInstance)get(VK_NULL_HANDLE, "vkCreateInstance");
    if (!create) return 0;
    VkApplicationInfo app = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .apiVersion = VK_API_VERSION_1_2,
    };
    VkInstanceCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app,
    };
    VkInstance instance = VK_NULL_HANDLE;
    if (create(&info, NULL, &instance) != VK_SUCCESS) return 0;
    PFN_vkDestroyInstance destroy =
        (PFN_vkDestroyInstance)get(instance, "vkDestroyInstance");
    PFN_vkEnumeratePhysicalDevices enumerate =
        (PFN_vkEnumeratePhysicalDevices)get(instance, "vkEnumeratePhysicalDevices");
    PFN_vkGetPhysicalDeviceProperties basic =
        (PFN_vkGetPhysicalDeviceProperties)get(instance, "vkGetPhysicalDeviceProperties");
    PFN_vkGetPhysicalDeviceProperties2 properties =
        (PFN_vkGetPhysicalDeviceProperties2)get(instance, "vkGetPhysicalDeviceProperties2");
    int accepted = 0;
    if (destroy && enumerate && basic && properties) {
        // The phone exposes one physical device. Do not let a different device
        // satisfy the check while the runtime might later choose another.
        uint32_t count = 0;
        VkPhysicalDevice device = VK_NULL_HANDLE;
        if (enumerate(instance, &count, NULL) == VK_SUCCESS && count == 1 &&
            enumerate(instance, &count, &device) == VK_SUCCESS && count == 1) {
            VkPhysicalDeviceProperties device_props;
            basic(device, &device_props);
            if (device_props.apiVersion >= VK_API_VERSION_1_2) {
                VkPhysicalDeviceDriverProperties driver = {
                    .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES,
                };
                VkPhysicalDeviceProperties2 props = {
                    .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
                    .pNext = &driver,
                };
                properties(device, &props);
                fprintf(stderr, "libidroid_vulkan: device %s, driver %s (id %u)\n",
                        props.properties.deviceName, driver.driverName, (unsigned)driver.driverID);
                accepted = driver.driverID == VK_DRIVER_ID_MESA_PANVK;
            }
        }
    }
    if (destroy) destroy(instance, NULL);
    return accepted;
}

static void open_loader(void) {
    const char* dir = getenv("IDROID_VULKAN_DRIVER_DIR");
    const char* hooks = getenv("IDROID_VULKAN_HOOK_DIR");
    const char* name = getenv("IDROID_VULKAN_DRIVER_NAME");
    if (!name) name = "libvulkan_freedreno.so";
    const char* require_driver = getenv("IDROID_VULKAN_REQUIRE_DRIVER");
    void* loader = NULL;
    if (dir && hooks)
        loader = adrenotools_open_libvulkan(RTLD_NOW, ADRENOTOOLS_DRIVER_CUSTOM, NULL, hooks, dir,
                                            name, NULL, NULL);
    if (loader) {
        fprintf(stderr, "libidroid_vulkan: the driver %s%s\n", dir, name);
    } else {
        if (require_driver && !strcmp(require_driver, "1")) {
            fprintf(stderr, "libidroid_vulkan: requested driver %s%s could not be loaded\n",
                    dir ? dir : "", name);
            return;
        }
        fprintf(stderr, "libidroid_vulkan: no driver %s%s: the system's\n", dir ? dir : "", name);
        loader = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    }
    if (loader) target = (PFN_vkGetInstanceProcAddr)dlsym(loader, "vkGetInstanceProcAddr");
    if (require_driver && !strcmp(require_driver, "1") &&
        !strcmp(name, "libvulkan_panfrost.so") && (!target || !is_panvk(target))) {
        fprintf(stderr, "libidroid_vulkan: requested PanVK was not identified; refusing this driver\n");
        target = NULL;
    }
}

__attribute__((visibility("default"))) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance,
                                                               const char* name) {
    pthread_once(&once, open_loader);
    return target ? target(instance, name) : NULL;
}
