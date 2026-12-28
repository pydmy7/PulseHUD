#include "FrameSender.h"

#include <vulkan/vk_layer.h>

#include <bit>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <new>
#include <unordered_map>

namespace {

struct Instance {
    VkInstance handle{};
    PFN_vkGetInstanceProcAddr get{};
    PFN_vkDestroyInstance destroy{};
};

struct Device {
    PFN_vkGetDeviceProcAddr get{};
    PFN_vkDestroyDevice destroy{};
    PFN_vkQueuePresentKHR present{};
};

// The loader places the dispatch table pointer at offset zero. An instance
// shares it with its physical devices, and a device shares it with its queues.
void* dispatchKey(const void* handle) {
    void* key = nullptr;
    if (handle) std::memcpy(&key, handle, sizeof(key));
    return key;
}

// Only hold the lock while copying a dispatch entry. Calling another layer
// under the lock could deadlock if that layer calls back into the loader.
template <class T> class Table {
    std::mutex mutex;
    std::unordered_map<void*, T> entries;

  public:
    bool insert(const void* handle, T value) {
        try {
            std::lock_guard lock(mutex);
            return entries.emplace(dispatchKey(handle), value).second;
        } catch (const std::bad_alloc&) {
            return false;
        }
    }

    T lookup(const void* handle, bool remove = false) {
        std::lock_guard lock(mutex);
        auto it = entries.find(dispatchKey(handle));
        if (it == entries.end()) return {};
        T value = it->second;
        if (remove) entries.erase(it);
        return value;
    }
};

Table<Instance> instances;
Table<Device> devices;

// Advance only the loader-provided link. Leave application extensions intact.
template <class T> auto nextLink(const void* chain, VkStructureType type) -> decltype(T{}.u.pLayerInfo) {
    auto node = static_cast<const VkBaseInStructure*>(chain);
    for (; node; node = node->pNext) {
        if (node->sType != type) continue;
        auto* info = const_cast<T*>(reinterpret_cast<const T*>(node));
        if (info->function != VK_LAYER_LINK_INFO) continue;
        auto* link = info->u.pLayerInfo;
        if (link) info->u.pLayerInfo = link->pNext;
        return link;
    }
    return nullptr;
}

VKAPI_ATTR VkResult VKAPI_CALL createInstance(const VkInstanceCreateInfo* info,
                                              const VkAllocationCallbacks* alloc, VkInstance* out) {
    auto* link =
        nextLink<VkLayerInstanceCreateInfo>(info->pNext, VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO);
    if (!link || !link->pfnNextGetInstanceProcAddr) return VK_ERROR_INITIALIZATION_FAILED;
    const auto get = link->pfnNextGetInstanceProcAddr;
    auto create = reinterpret_cast<PFN_vkCreateInstance>(get(nullptr, "vkCreateInstance"));
    if (!create) return VK_ERROR_INITIALIZATION_FAILED;
    const auto result = create(info, alloc, out);
    if (result != VK_SUCCESS) return result;

    auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(get(*out, "vkDestroyInstance"));
    if (!instances.insert(*out, {*out, get, destroy})) {
        destroy(*out, alloc);
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    return result;
}

VKAPI_ATTR void VKAPI_CALL destroyInstance(VkInstance instance, const VkAllocationCallbacks* alloc) {
    if (auto next = instances.lookup(instance, true).destroy) next(instance, alloc);
}

VKAPI_ATTR VkResult VKAPI_CALL createDevice(VkPhysicalDevice physical, const VkDeviceCreateInfo* info,
                                            const VkAllocationCallbacks* alloc, VkDevice* out) {
    const auto instance = instances.lookup(physical);
    auto* link = nextLink<VkLayerDeviceCreateInfo>(info->pNext, VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
    if (!instance.handle || !link || !link->pfnNextGetInstanceProcAddr || !link->pfnNextGetDeviceProcAddr)
        return VK_ERROR_INITIALIZATION_FAILED;
    auto create = reinterpret_cast<PFN_vkCreateDevice>(
        link->pfnNextGetInstanceProcAddr(instance.handle, "vkCreateDevice"));
    if (!create) return VK_ERROR_INITIALIZATION_FAILED;
    const auto get = link->pfnNextGetDeviceProcAddr;
    const auto result = create(physical, info, alloc, out);
    if (result != VK_SUCCESS) return result;

    auto destroy = reinterpret_cast<PFN_vkDestroyDevice>(get(*out, "vkDestroyDevice"));
    auto present = reinterpret_cast<PFN_vkQueuePresentKHR>(get(*out, "vkQueuePresentKHR"));
    if (!devices.insert(*out, {get, destroy, present})) {
        destroy(*out, alloc);
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    return result;
}

VKAPI_ATTR void VKAPI_CALL destroyDevice(VkDevice device, const VkAllocationCallbacks* alloc) {
    if (auto next = devices.lookup(device, true).destroy) next(device, alloc);
}

bool presented(VkResult status) { return status == VK_SUCCESS || status == VK_SUBOPTIMAL_KHR; }

bool surfaceRejected(VkResult status) {
#if defined(VK_EXT_present_timing)
    if (status == VK_ERROR_PRESENT_TIMING_QUEUE_FULL_EXT) return true;
#endif
    return status == VK_ERROR_OUT_OF_DATE_KHR || status == VK_ERROR_SURFACE_LOST_KHR ||
           status == VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT;
}

VKAPI_ATTR VkResult VKAPI_CALL queuePresent(VkQueue queue, const VkPresentInfoKHR* info) {
    const auto next = devices.lookup(queue).present;
    if (!next) return VK_ERROR_EXTENSION_NOT_PRESENT;
    const auto result = next(queue, info);
    // A surface can fail independently in a multi-swapchain call. On a
    // submission failure (device lost, out of memory), pResults may be unset.
    if (!presented(result) && (!info->pResults || !surfaceRejected(result))) return result;
    for (uint32_t i = 0; i < info->swapchainCount; ++i) {
        if (presented(info->pResults ? info->pResults[i] : result))
            pulseSendFrame(std::bit_cast<uint64_t>(info->pSwapchains[i]));
    }
    return result;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL getDeviceProcAddr(VkDevice device, const char* name) {
    const auto entry = devices.lookup(device);
    if (!entry.get) return nullptr;
    if (!std::strcmp(name, "vkGetDeviceProcAddr"))
        return reinterpret_cast<PFN_vkVoidFunction>(getDeviceProcAddr);
    if (!std::strcmp(name, "vkDestroyDevice")) return reinterpret_cast<PFN_vkVoidFunction>(destroyDevice);
    if (!std::strcmp(name, "vkQueuePresentKHR") && entry.present)
        return reinterpret_cast<PFN_vkVoidFunction>(queuePresent);
    return entry.get(device, name);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL getInstanceProcAddr(VkInstance instance, const char* name) {
    if (!std::strcmp(name, "vkGetInstanceProcAddr"))
        return reinterpret_cast<PFN_vkVoidFunction>(getInstanceProcAddr);
    if (!std::strcmp(name, "vkCreateInstance")) return reinterpret_cast<PFN_vkVoidFunction>(createInstance);
    if (!instance) return nullptr;
    if (!std::strcmp(name, "vkDestroyInstance")) return reinterpret_cast<PFN_vkVoidFunction>(destroyInstance);
    if (!std::strcmp(name, "vkCreateDevice")) return reinterpret_cast<PFN_vkVoidFunction>(createDevice);
    if (!std::strcmp(name, "vkGetDeviceProcAddr"))
        return reinterpret_cast<PFN_vkVoidFunction>(getDeviceProcAddr);
    if (!std::strcmp(name, "vkDestroyDevice")) return reinterpret_cast<PFN_vkVoidFunction>(destroyDevice);
    const auto entry = instances.lookup(instance);
    auto next = entry.get ? entry.get(instance, name) : nullptr;
    if (next && !std::strcmp(name, "vkQueuePresentKHR"))
        return reinterpret_cast<PFN_vkVoidFunction>(queuePresent);
    return next;
}

}  // namespace

extern "C" __attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL
vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface* info) {
    if (!info || info->sType != LAYER_NEGOTIATE_INTERFACE_STRUCT || info->loaderLayerInterfaceVersion < 2)
        return VK_ERROR_INITIALIZATION_FAILED;
    info->loaderLayerInterfaceVersion = 2;
    info->pfnGetInstanceProcAddr = getInstanceProcAddr;
    info->pfnGetDeviceProcAddr = getDeviceProcAddr;
    info->pfnGetPhysicalDeviceProcAddr = nullptr;
    return VK_SUCCESS;
}
