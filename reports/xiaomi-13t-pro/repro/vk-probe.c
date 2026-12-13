// SPDX-License-Identifier: GPL-3.0-or-later
#define VK_NO_PROTOTYPES
#include <dlfcn.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan_core.h>

#define LOAD(scope, name) PFN_##name name = (PFN_##name)get(scope, #name)
#define CHECK(call) do { VkResult result = (call); if (result != VK_SUCCESS) { \
    printf("{\"stage\":\"%s\",\"result\":%d}\n", #call, result); return 1; \
} } while (0)


#define DEVICE_LOAD(name) PFN_##name name = (PFN_##name) get_device(device, #name)

static int run_bda(VkDevice device, VkPhysicalDevice physical, uint32_t family,
                   PFN_vkGetDeviceProcAddr get_device, PFN_vkGetPhysicalDeviceMemoryProperties memory_properties) {
    DEVICE_LOAD(vkCreateBuffer);
    DEVICE_LOAD(vkGetBufferMemoryRequirements);
    DEVICE_LOAD(vkAllocateMemory);
    DEVICE_LOAD(vkBindBufferMemory);
    DEVICE_LOAD(vkMapMemory);
    DEVICE_LOAD(vkGetBufferDeviceAddress);
    DEVICE_LOAD(vkCreateShaderModule);
    DEVICE_LOAD(vkCreatePipelineLayout);
    DEVICE_LOAD(vkCreateComputePipelines);
    DEVICE_LOAD(vkCreateCommandPool);
    DEVICE_LOAD(vkAllocateCommandBuffers);
    DEVICE_LOAD(vkBeginCommandBuffer);
    DEVICE_LOAD(vkCmdBindPipeline);
    DEVICE_LOAD(vkCmdPushConstants);
    DEVICE_LOAD(vkCmdDispatch);
    DEVICE_LOAD(vkCmdPipelineBarrier);
    DEVICE_LOAD(vkEndCommandBuffer);
    DEVICE_LOAD(vkGetDeviceQueue);
    DEVICE_LOAD(vkCreateFence);
    DEVICE_LOAD(vkQueueSubmit);
    DEVICE_LOAD(vkWaitForFences);
    DEVICE_LOAD(vkDestroyFence);
    DEVICE_LOAD(vkDestroyCommandPool);
    DEVICE_LOAD(vkDestroyPipeline);
    DEVICE_LOAD(vkDestroyPipelineLayout);
    DEVICE_LOAD(vkDestroyShaderModule);
    DEVICE_LOAD(vkUnmapMemory);
    DEVICE_LOAD(vkDestroyBuffer);
    DEVICE_LOAD(vkFreeMemory);
    const VkBufferCreateInfo buffer_info = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 16,
        .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
    };
    VkBuffer buffer;
    CHECK(vkCreateBuffer(device, &buffer_info, NULL, &buffer));
    VkMemoryRequirements requirements;
    vkGetBufferMemoryRequirements(device, buffer, &requirements);
    VkPhysicalDeviceMemoryProperties memory;
    memory_properties(physical, &memory);
    const VkMemoryPropertyFlags host_flags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t type = 0;
    while (type < memory.memoryTypeCount &&
           (!(requirements.memoryTypeBits & (1u << type)) ||
            (memory.memoryTypes[type].propertyFlags & host_flags) != host_flags)) type++;
    if (type == memory.memoryTypeCount) {
        fputs("No host-coherent memory for addressable buffer\n", stderr);
        return 1;
    }
    const VkMemoryAllocateFlagsInfo flags = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT,
    };
    const VkMemoryAllocateInfo allocation = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &flags,
        .allocationSize = requirements.size, .memoryTypeIndex = type,
    };
    VkDeviceMemory block;
    CHECK(vkAllocateMemory(device, &allocation, NULL, &block));
    CHECK(vkBindBufferMemory(device, buffer, block, 0));
    void *mapped;
    CHECK(vkMapMemory(device, block, 0, VK_WHOLE_SIZE, 0, &mapped));
    const uint64_t sentinel = UINT64_C(0xfedcba9876543210);
    const uint64_t initial = UINT64_C(0xa3b275eafedcba98);
    const uint64_t addend = UINT64_C(0x08a0bef490000000);
    const uint64_t expected = ((initial + addend) << 5) ^ UINT64_C(0x0123456789abcdef);
    uint64_t *words = mapped;
    words[0] = sentinel;
    words[1] = initial;
    const VkBufferDeviceAddressInfo address_info = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = buffer,
    };
    uint64_t inputs[] = {vkGetBufferDeviceAddress(device, &address_info), sizeof(uint64_t), addend};
    if (!inputs[0]) { fputs("Vulkan returned a zero device address\n", stderr); return 1; }
    FILE *file = fopen("bda.spv", "rb");
    if (!file) { perror("bda.spv"); return 1; }
    uint32_t code[2048];
    const size_t code_size = fread(code, 1, sizeof(code), file);
    fclose(file);
    if (!code_size || code_size == sizeof(code) || code_size % sizeof(uint32_t)) return 1;
    const VkShaderModuleCreateInfo module_info = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = code_size, .pCode = code,
    };
    VkShaderModule module;
    CHECK(vkCreateShaderModule(device, &module_info, NULL, &module));
    const VkPushConstantRange range = { .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .size = sizeof(inputs) };
    const VkPipelineLayoutCreateInfo layout_info = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .pushConstantRangeCount = 1, .pPushConstantRanges = &range,
    };
    VkPipelineLayout layout;
    CHECK(vkCreatePipelineLayout(device, &layout_info, NULL, &layout));
    const VkComputePipelineCreateInfo pipeline_info = {
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout,
        .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                   .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main" },
    };
    VkPipeline pipeline;
    CHECK(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &pipeline_info, NULL, &pipeline));
    const VkCommandPoolCreateInfo pool_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = family,
    };
    VkCommandPool pool;
    CHECK(vkCreateCommandPool(device, &pool_info, NULL, &pool));
    const VkCommandBufferAllocateInfo command_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1,
    };
    VkCommandBuffer command;
    CHECK(vkAllocateCommandBuffers(device, &command_info, &command));
    const VkCommandBufferBeginInfo begin = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    CHECK(vkBeginCommandBuffer(command, &begin));
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    vkCmdPushConstants(command, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(inputs), inputs);
    vkCmdDispatch(command, 1, 1, 1);
    const VkMemoryBarrier barrier = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
    };
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                         0, 1, &barrier, 0, NULL, 0, NULL);
    CHECK(vkEndCommandBuffer(command));
    VkQueue queue;
    vkGetDeviceQueue(device, family, 0, &queue);
    const VkFenceCreateInfo fence_info = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    VkFence fence;
    CHECK(vkCreateFence(device, &fence_info, NULL, &fence));
    const VkSubmitInfo submit = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &command,
    };
    CHECK(vkQueueSubmit(queue, 1, &submit, fence));
    CHECK(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_C(3000000000)));
    int pass = words[0] == sentinel && words[1] == expected;
    printf("{\"bdaCompute\":\"%s\",\"bytesAllocated\":%" PRIu64
           ",\"memoryType\":%u,\"expected\":\"0x%016" PRIx64 "\",\"observed\":\"0x%016" PRIx64
           "\",\"sentinelPreserved\":%s}\n", pass ? "passed" : "failed", (uint64_t)requirements.size,
           type, expected, words[1], words[0] == sentinel ? "true" : "false");
    vkDestroyFence(device, fence, NULL);
    vkDestroyCommandPool(device, pool, NULL);
    vkDestroyPipeline(device, pipeline, NULL);
    vkDestroyPipelineLayout(device, layout, NULL);
    vkDestroyShaderModule(device, module, NULL);
    vkUnmapMemory(device, block);
    vkDestroyBuffer(device, buffer, NULL);
    vkFreeMemory(device, block, NULL);
    return !pass;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc != 3) return 2;
    const unsigned expected = (unsigned)strtoul(argv[2], NULL, 10);
    void *loader = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!loader) {
        fprintf(stderr, "dlopen %s: %s\n", argv[1], dlerror());
        return 1;
    }
    PFN_vkGetInstanceProcAddr get = (PFN_vkGetInstanceProcAddr)dlsym(loader, "vkGetInstanceProcAddr");
    if (!get) get = (PFN_vkGetInstanceProcAddr)dlsym(loader, "vk_icdGetInstanceProcAddr");
    if (!get) { fputs("No standard Vulkan or ICD entry point\n", stderr); return 1; }
    LOAD(VK_NULL_HANDLE, vkCreateInstance);
    if (!vkCreateInstance) { fputs("No vkCreateInstance\n", stderr); return 1; }
    const VkApplicationInfo application = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_2,
    };
    const VkInstanceCreateInfo instance_info = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &application,
    };
    VkInstance instance = VK_NULL_HANDLE;
    CHECK(vkCreateInstance(&instance_info, NULL, &instance));
    LOAD(instance, vkEnumeratePhysicalDevices);
    LOAD(instance, vkDestroyInstance);
    LOAD(instance, vkGetPhysicalDeviceProperties);
    LOAD(instance, vkGetPhysicalDeviceMemoryProperties);
    LOAD(instance, vkGetPhysicalDeviceProperties2);
    LOAD(instance, vkGetPhysicalDeviceFeatures2);
    LOAD(instance, vkGetPhysicalDeviceQueueFamilyProperties);
    LOAD(instance, vkCreateDevice);
    LOAD(instance, vkGetDeviceProcAddr);
    uint32_t count = 0;
    CHECK(vkEnumeratePhysicalDevices(instance, &count, NULL));
    if (count != 1) { printf("{\"physicalDeviceCount\":%u}\n", count); return 1; }
    VkPhysicalDevice physical;
    CHECK(vkEnumeratePhysicalDevices(instance, &count, &physical));
    VkPhysicalDeviceProperties basic;
    vkGetPhysicalDeviceProperties(physical, &basic);
    if (basic.apiVersion < VK_API_VERSION_1_2) {
        printf("{\"apiVersion\":%u}\n", basic.apiVersion);
        return 1;
    }
    VkPhysicalDeviceDriverProperties driver = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES };
    VkPhysicalDeviceSubgroupProperties subgroup = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES, .pNext = &driver,
    };
    VkPhysicalDeviceProperties2 props = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &subgroup,
    };
    vkGetPhysicalDeviceProperties2(physical, &props);
    VkPhysicalDeviceVulkan12Features v12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
    VkPhysicalDeviceFeatures2 features = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &v12,
    };
    vkGetPhysicalDeviceFeatures2(physical, &features);
    printf("{\"device\":\"%s\",\"driverID\":%u,\"driver\":\"%s\",\"driverInfo\":\"%s\","
           "\"apiVersion\":%u,\"shaderInt64\":%u,\"bufferDeviceAddress\":%u,\"subgroupSize\":%u}\n",
           props.properties.deviceName, driver.driverID, driver.driverName, driver.driverInfo,
           props.properties.apiVersion, features.features.shaderInt64, v12.bufferDeviceAddress,
           subgroup.subgroupSize);
    if (driver.driverID != expected) {
        fprintf(stderr, "Wrong driver: expected ID %u\n", expected);
        return 1;
    }
    uint32_t queue_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &queue_count, NULL);
    VkQueueFamilyProperties *queues = calloc(queue_count, sizeof(*queues));
    if (!queues) return 1;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &queue_count, queues);
    uint32_t graphics = 0;
    while (graphics < queue_count &&
           (queues[graphics].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) !=
           (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) graphics++;
    free(queues);
    if (graphics == queue_count) { fputs("No graphics and compute queue\n", stderr); return 1; }
    const float priority = 1.0f;
    const VkDeviceQueueCreateInfo queue = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = graphics,
        .queueCount = 1, .pQueuePriorities = &priority,
    };
    const VkPhysicalDeviceVulkan12Features enabled12 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
        .bufferDeviceAddress = v12.bufferDeviceAddress,
    };
    const VkPhysicalDeviceFeatures enabled = { .shaderInt64 = features.features.shaderInt64 };
    const VkDeviceCreateInfo device_info = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &enabled12,
        .queueCreateInfoCount = 1, .pQueueCreateInfos = &queue, .pEnabledFeatures = &enabled,
    };
    VkDevice device;
    CHECK(vkCreateDevice(physical, &device_info, NULL, &device));
    puts("{\"logicalDevice\":\"created\"}");
    int status = 0;
    if (features.features.shaderInt64 && v12.bufferDeviceAddress)
        status = run_bda(device, physical, graphics, vkGetDeviceProcAddr, vkGetPhysicalDeviceMemoryProperties);
    else
        puts("{\"bdaCompute\":\"skipped missing shaderInt64 or bufferDeviceAddress\"}");
    PFN_vkDestroyDevice destroy_device = (PFN_vkDestroyDevice)vkGetDeviceProcAddr(device, "vkDestroyDevice");
    destroy_device(device, NULL);
    vkDestroyInstance(instance, NULL);
    dlclose(loader);
    return status;
}
