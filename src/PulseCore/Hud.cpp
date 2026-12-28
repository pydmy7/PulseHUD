#include "Hud.h"
#include "config/config.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <imgui.h>
#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
// Only a small transparent tile is rendered. No swap chain is created, so
// drawing the counter cannot itself generate presentations to be counted.
constexpr VkExtent2D maximum{640, 160};
constexpr auto format = VK_FORMAT_B8G8R8A8_UNORM;

void check(VkResult status) {
    if (status < 0) throw std::runtime_error("Vulkan error " + std::to_string(status));
}

bool supports(std::span<const VkExtensionProperties> extensions, std::string_view name) {
    return std::ranges::any_of(extensions, [name](const auto& item) { return name == item.extensionName; });
}

void drawText(int fps, float scale) {
    const auto number = fps > 0 ? std::to_string(fps) : std::string("N/A");
    auto* list = ImGui::GetForegroundDrawList();
    auto* font = ImGui::GetFont();
    const float size = std::round(22 * scale);
    const auto label = [&](const char* text, float x, bool bold) {
        const float left = std::round(x * scale);
        const float top = std::round(6 * scale);
        const auto draw = [&](float dx, float dy, ImU32 color) {
            list->AddText(font, size, {left + dx, top + dy}, color, text);
        };
        const float edge = std::max(1.f, std::round(scale * .7f));
        draw(0, edge * 2, IM_COL32(0, 0, 0, 85));
        for (float dx : {-edge, edge})
            for (float dy : {-edge, edge})
                draw(dx, dy, IM_COL32(4, 10, 20, 78));
        draw(0, 0, IM_COL32_WHITE);
        if (bold) draw(edge, 0, IM_COL32_WHITE);
    };
    label("FPS", 4, false);
    label(number.c_str(), 48, true);
}
}  // namespace

struct Hud::Impl {
    Impl() = default;
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;

#ifdef _WIN32
    HMODULE loader{};
#endif
    VkInstance instance{};
    VkPhysicalDevice adapter{};
    VkDevice device{};
    VkQueue queue{};
    uint32_t family{};
    VkCommandPool pool{};
    VkCommandBuffer commands{};
    VkFence fence{};
    VkRenderPass pass{};
    VkImage image{};
    VkDeviceMemory imageMemory{};
    VkImageView view{};
    VkFramebuffer framebuffer{};
    VkBuffer staging{};
    VkDeviceMemory stagingMemory{};
    void* mapped{};
    ImGuiContext* context{};
    int displayed = -1;
    float scale = 0;
    int width = 0;
    int height = 0;

    ~Impl() {
        if (device) vkDeviceWaitIdle(device);
        if (context) {
            ImGui::SetCurrentContext(context);
            if (ImGui::GetIO().BackendRendererUserData) ImGui_ImplVulkan_Shutdown();
            ImGui::DestroyContext(context);
        }
        if (device) {
            if (mapped) vkUnmapMemory(device, stagingMemory);
            vkDestroyFence(device, fence, nullptr);
            vkDestroyCommandPool(device, pool, nullptr);
            vkDestroyFramebuffer(device, framebuffer, nullptr);
            vkDestroyImageView(device, view, nullptr);
            vkDestroyImage(device, image, nullptr);
            vkFreeMemory(device, imageMemory, nullptr);
            vkDestroyBuffer(device, staging, nullptr);
            vkFreeMemory(device, stagingMemory, nullptr);
            vkDestroyRenderPass(device, pass, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        if (instance) vkDestroyInstance(instance, nullptr);
        volkFinalize();
#ifdef _WIN32
        if (loader) FreeLibrary(loader);
#endif
    }

    void openInstance() {
#ifdef _WIN32
        loader = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        const auto getProc = loader ? GetProcAddress(loader, "vkGetInstanceProcAddr") : nullptr;
        if (!getProc) throw std::runtime_error("Vulkan runtime unavailable");
        volkInitializeCustom(std::bit_cast<PFN_vkGetInstanceProcAddr>(getProc));
#else
        check(volkInitialize());
#endif
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = PULSEHUD_NAME;
        app.apiVersion = VK_API_VERSION_1_0;
        VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        info.pApplicationInfo = &app;
        uint32_t count = 0;
        check(vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr));
        std::vector<VkExtensionProperties> extensions(count);
        check(vkEnumerateInstanceExtensionProperties(nullptr, &count, extensions.data()));
        std::array<const char*, 2> enabled{};
        constexpr auto portable = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
        if (supports(extensions, portable)) {
            enabled[info.enabledExtensionCount++] = portable;
            info.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
        }
        // Vulkan 1.0 needs this instance extension for the MoltenVK portability subset.
        constexpr auto properties = VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME;
        if (supports(extensions, properties)) enabled[info.enabledExtensionCount++] = properties;
        info.ppEnabledExtensionNames = enabled.data();
        check(vkCreateInstance(&info, nullptr, &instance));
        volkLoadInstanceOnly(instance);
    }

    void openDevice() {
        uint32_t count = 0;
        std::vector<VkExtensionProperties> extensions;
        check(vkEnumeratePhysicalDevices(instance, &count, nullptr));
        std::vector<VkPhysicalDevice> candidates(count);
        check(vkEnumeratePhysicalDevices(instance, &count, candidates.data()));
        for (auto gpu : candidates) {
            VkFormatProperties props{};
            vkGetPhysicalDeviceFormatProperties(gpu, format, &props);
            if (!(props.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT)) continue;
            vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, nullptr);
            std::vector<VkQueueFamilyProperties> families(count);
            vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, families.data());
            for (family = 0; family < count; ++family) {
                if (families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT) break;
            }
            if (family == count) continue;
            constexpr float priority = 0.5f;
            VkDeviceQueueCreateInfo queues{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
            queues.queueFamilyIndex = family;
            queues.queueCount = 1;
            queues.pQueuePriorities = &priority;
            VkDeviceCreateInfo create{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
            create.queueCreateInfoCount = 1;
            create.pQueueCreateInfos = &queues;
            check(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &count, nullptr));
            extensions.resize(count);
            check(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &count, extensions.data()));
            const char* subset = "VK_KHR_portability_subset";
            if (supports(extensions, subset)) {
                create.enabledExtensionCount = 1;
                create.ppEnabledExtensionNames = &subset;
            }
            if (vkCreateDevice(gpu, &create, nullptr, &device) == VK_SUCCESS) {
                adapter = gpu;
                volkLoadDevice(device);
                vkGetDeviceQueue(device, family, 0, &queue);
                return;
            }
        }
        throw std::runtime_error("No compatible Vulkan graphics queue");
    }

    VkDeviceMemory allocate(VkMemoryRequirements req, VkMemoryPropertyFlags flags) {
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(adapter, &properties);
        for (uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
            if (!(req.memoryTypeBits & (1u << i)) ||
                (properties.memoryTypes[i].propertyFlags & flags) != flags)
                continue;
            VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            alloc.allocationSize = req.size;
            alloc.memoryTypeIndex = i;
            VkDeviceMemory memory{};
            check(vkAllocateMemory(device, &alloc, nullptr, &memory));
            return memory;
        }
        throw std::runtime_error("No compatible Vulkan memory type");
    }

    void makeTarget() {
        VkImageCreateInfo texture{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        texture.imageType = VK_IMAGE_TYPE_2D;
        texture.format = format;
        texture.extent = {maximum.width, maximum.height, 1};
        texture.mipLevels = texture.arrayLayers = 1;
        texture.samples = VK_SAMPLE_COUNT_1_BIT;
        texture.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        check(vkCreateImage(device, &texture, nullptr, &image));
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(device, image, &req);
        imageMemory = allocate(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        check(vkBindImageMemory(device, image, imageMemory, 0));
        VkImageViewCreateInfo imageView{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        imageView.image = image;
        imageView.viewType = VK_IMAGE_VIEW_TYPE_2D;
        imageView.format = format;
        imageView.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        check(vkCreateImageView(device, &imageView, nullptr, &view));

        VkAttachmentDescription color{};
        color.format = format;
        color.samples = VK_SAMPLE_COUNT_1_BIT;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        color.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        VkAttachmentReference attachment{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription subpass{};
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &attachment;
        VkSubpassDependency copyReady{0,
                                      VK_SUBPASS_EXTERNAL,
                                      VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                      VK_PIPELINE_STAGE_TRANSFER_BIT,
                                      VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                      VK_ACCESS_TRANSFER_READ_BIT,
                                      0};
        VkRenderPassCreateInfo render{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        render.attachmentCount = render.subpassCount = render.dependencyCount = 1;
        render.pAttachments = &color;
        render.pSubpasses = &subpass;
        render.pDependencies = &copyReady;
        check(vkCreateRenderPass(device, &render, nullptr, &pass));
        VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fb.renderPass = pass;
        fb.attachmentCount = fb.layers = 1;
        fb.pAttachments = &view;
        fb.width = maximum.width;
        fb.height = maximum.height;
        check(vkCreateFramebuffer(device, &fb, nullptr, &framebuffer));

        VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        buffer.size = maximum.width * maximum.height * 4;
        buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        check(vkCreateBuffer(device, &buffer, nullptr, &staging));
        vkGetBufferMemoryRequirements(device, staging, &req);
        stagingMemory =
            allocate(req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(vkBindBufferMemory(device, staging, stagingMemory, 0));
        check(vkMapMemory(device, stagingMemory, 0, VK_WHOLE_SIZE, 0, &mapped));
    }

    void init() {
        openInstance();
        openDevice();
        makeTarget();
        VkCommandPoolCreateInfo create{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        create.queueFamilyIndex = family;
        check(vkCreateCommandPool(device, &create, nullptr, &pool));
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocate.commandPool = pool;
        allocate.commandBufferCount = 1;
        check(vkAllocateCommandBuffers(device, &allocate, &commands));
        VkFenceCreateInfo sync{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        check(vkCreateFence(device, &sync, nullptr, &fence));

        IMGUI_CHECKVERSION();
        context = ImGui::CreateContext();
        ImGui::SetCurrentContext(context);
        auto& io = ImGui::GetIO();
        io.IniFilename = io.LogFilename = nullptr;
        io.Fonts->AddFontDefaultVector();
        ImGui_ImplVulkan_InitInfo init{};
        init.ApiVersion = VK_API_VERSION_1_0;
        init.Instance = instance;
        init.PhysicalDevice = adapter;
        init.Device = device;
        init.QueueFamily = family;
        init.Queue = queue;
        init.DescriptorPoolSize = 16;
        init.MinImageCount = init.ImageCount = 2;
        init.PipelineInfoMain.RenderPass = pass;
        init.CheckVkResultFn = check;
        if (!ImGui_ImplVulkan_Init(&init)) throw std::runtime_error("ImGui Vulkan initialization failed");
    }

    void draw(int fps, float dpiScale) {
        if (fps == displayed && dpiScale == scale) return;
        ImGui::SetCurrentContext(context);
        const int digits = static_cast<int>(std::to_string(fps).size());
        const int logicalWidth = 90 + 13 * std::max(0, digits - 3);
        width =
            std::min(static_cast<int>(maximum.width), static_cast<int>(std::lround(logicalWidth * dpiScale)));
        height = static_cast<int>(std::lround(34 * dpiScale));
        ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
        ImGui_ImplVulkan_NewFrame();
        ImGui::NewFrame();
        drawText(fps, dpiScale);
        ImGui::Render();
        copyToHost();
        displayed = fps;
        scale = dpiScale;
    }

    void copyToHost() {
        check(vkResetCommandPool(device, pool, 0));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(commands, &begin));
        VkClearValue clear{};
        VkRenderPassBeginInfo area{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        area.renderPass = pass;
        area.framebuffer = framebuffer;
        area.renderArea.extent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height)};
        area.clearValueCount = 1;
        area.pClearValues = &clear;
        vkCmdBeginRenderPass(commands, &area, VK_SUBPASS_CONTENTS_INLINE);
        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), commands);
        vkCmdEndRenderPass(commands);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {area.renderArea.extent.width, area.renderArea.extent.height, 1};
        vkCmdCopyImageToBuffer(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, staging, 1, &region);
        VkMemoryBarrier ready{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        ready.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        ready.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1,
                             &ready, 0, nullptr, 0, nullptr);
        check(vkEndCommandBuffer(commands));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &commands;
        check(vkResetFences(device, 1, &fence));
        check(vkQueueSubmit(queue, 1, &submit, fence));
        check(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX));
    }
};

Hud::Hud() : impl(std::make_unique<Impl>()) {
    try {
        impl->init();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "PulseHUD: %s\n", e.what());
        impl.reset();
    }
}

Hud::~Hud() = default;

bool Hud::render(int fps, float scale) {
    if (!impl || !std::isfinite(scale)) return false;
    try {
        impl->draw(std::max(fps, 0), std::clamp(scale, 0.5f, 4.f));
        return true;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "PulseHUD: %s\n", e.what());
        impl.reset();
        return false;
    }
}

std::span<const uint8_t> Hud::pixels() const noexcept {
    if (!impl) return {};
    return {static_cast<const uint8_t*>(impl->mapped), static_cast<std::size_t>(width()) * height() * 4};
}
int Hud::width() const noexcept { return impl ? impl->width : 0; }
int Hud::height() const noexcept { return impl ? impl->height : 0; }
