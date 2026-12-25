#include "stdafx.h"
#include "Managers/vk_MemoryManager.h"
#include "Managers/vk_PipelineCache.h"
#include "Managers/vk_DescriptorManager.h"
#include "Resources/vk_BufferUtils.h"
#include "Resources/vk_TextureUtils.h"
#ifdef VK_ENABLE_TESTS
#include "Tests/Layer4_Validation/vk_DebugMessenger.h"
#include "Tests/vk_TestRunner.h"
#endif

#ifndef CHK_VK
#define CHK_VK(expr) do { VkResult res = (expr); R_ASSERT3(res == VK_SUCCESS, "Vulkan error in vk_HW.cpp", #expr); } while(0)
#endif

// Forward declared in vk_test_hw.cpp
extern BOOL xrRender_test_surface(HWND hWnd);

bool g_bVulkanDebugLog = false;
bool g_vkMtDiagEnabled = false;

// [Phase 11] Global function pointer for VK_KHR_push_descriptor
PFN_vkCmdPushDescriptorSetKHR g_vkCmdPushDescriptorSetKHR = nullptr;

// Vulkan 1.3 Extended Dynamic States
PFN_vkCmdBindVertexBuffers2     g_vkCmdBindVertexBuffers2   = nullptr;
PFN_vkCmdSetFrontFace           g_vkCmdSetFrontFace         = nullptr;
PFN_vkCmdSetCullMode            g_vkCmdSetCullMode          = nullptr;
PFN_vkCmdSetDepthTestEnable     g_vkCmdSetDepthTestEnable   = nullptr;
PFN_vkCmdSetStencilTestEnable   g_vkCmdSetStencilTestEnable = nullptr;
PFN_vkCmdSetStencilOp           g_vkCmdSetStencilOp         = nullptr;
PFN_vkCmdSetStencilCompareMask  g_vkCmdSetStencilCompareMask = nullptr;
PFN_vkCmdSetStencilWriteMask    g_vkCmdSetStencilWriteMask   = nullptr;
PFN_vkCmdSetStencilReference    g_vkCmdSetStencilReference   = nullptr;
PFN_vkCmdSetDepthWriteEnable    g_vkCmdSetDepthWriteEnable  = nullptr;
PFN_vkCmdSetDepthCompareOp      g_vkCmdSetDepthCompareOp    = nullptr;
PFN_vkCmdSetPrimitiveTopology   g_vkCmdSetPrimitiveTopology = nullptr;

// Vulkan Debug Utils
PFN_vkCmdBeginDebugUtilsLabelEXT  g_vkCmdBeginDebugUtilsLabelEXT  = nullptr;
PFN_vkCmdEndDebugUtilsLabelEXT    g_vkCmdEndDebugUtilsLabelEXT    = nullptr;
PFN_vkCmdInsertDebugUtilsLabelEXT g_vkCmdInsertDebugUtilsLabelEXT = nullptr;
PFN_vkSetDebugUtilsObjectNameEXT  g_vkSetDebugUtilsObjectNameEXT  = nullptr;

// ─── CHW constructor / destructor ────────────────────────────────────────────

CHW::CHW()
    : m_move_window(true)
    , maxRefreshRate(0)
{
}

CHW::~CHW()
{
    DestroyDevice();
}

// ─── CreateD3D — create VkInstance (equivalent to D3D object creation) ───────

void CHW::CreateD3D()
{
    g_vkMtDiagEnabled = !!strstr(Core.Params, "-vk_mt_diag");
    VkApplicationInfo ai{};
    ai.sType              = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    ai.pApplicationName   = "S.T.A.L.K.E.R. X-Ray VK";
    ai.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    ai.apiVersion         = VK_MAKE_API_VERSION(0, 1, 4, 0);

    xr_vector<const char*> instanceExtensions;
    instanceExtensions.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
    instanceExtensions.push_back(VK_KHR_WIN32_SURFACE_EXTENSION_NAME);

    // Query supported instance extensions to enable VK_EXT_debug_utils whenever available
    uint32_t extCount = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &extCount, nullptr);
    xr_vector<VkExtensionProperties> availableExts(extCount);
    if (extCount > 0)
        vkEnumerateInstanceExtensionProperties(nullptr, &extCount, availableExts.data());

    bool hasDebugUtils = false;
    m_vkHasGetSurfaceCaps2 = false;
    for (const auto& ext : availableExts)
    {
        if (xr_strcmp(ext.extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0)
            hasDebugUtils = true;
        else if (xr_strcmp(ext.extensionName, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME) == 0)
            m_vkHasGetSurfaceCaps2 = true;
    }

    if (hasDebugUtils)
    {
        instanceExtensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }
    if (m_vkHasGetSurfaceCaps2)
    {
        instanceExtensions.push_back(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
    }

    xr_vector<const char*> instanceLayers;

    VkValidationFeatureEnableEXT enables[] = {
        VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT,
        //VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_EXT,
        //VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_RESERVE_BINDING_SLOT_EXT,
    };
    VkValidationFeaturesEXT vf{ VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT };
    vf.enabledValidationFeatureCount = _countof(enables);
    vf.pEnabledValidationFeatures    = enables;

#ifdef VK_ENABLE_TESTS
    if (strstr(Core.Params, "-vkdebug"))
    {
        xrLogger::SetImmediateMode(true);
        instanceLayers.push_back("VK_LAYER_KHRONOS_validation");
        instanceExtensions.push_back(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
        g_bVulkanDebugLog = true;
    }
#endif

    VkInstanceCreateInfo ci{};
    ci.sType                   = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo        = &ai;
    ci.enabledExtensionCount   = (uint32_t)instanceExtensions.size();
    ci.ppEnabledExtensionNames = instanceExtensions.data();
    ci.enabledLayerCount       = (uint32_t)instanceLayers.size();
    ci.ppEnabledLayerNames     = instanceLayers.data();

#ifdef VK_ENABLE_TESTS
    if (strstr(Core.Params, "-vkdebug"))
    {
        ci.pNext = &vf;
    }
#endif

    VkResult res = vkCreateInstance(&ci, nullptr, &m_vkInstance);
    R_ASSERT2(res == VK_SUCCESS, "CHW::CreateD3D — vkCreateInstance failed");

    Msg("* VK: instance created");

    if (hasDebugUtils)
    {
        g_vkCmdBeginDebugUtilsLabelEXT  = (PFN_vkCmdBeginDebugUtilsLabelEXT)vkGetInstanceProcAddr(m_vkInstance, "vkCmdBeginDebugUtilsLabelEXT");
        g_vkCmdEndDebugUtilsLabelEXT    = (PFN_vkCmdEndDebugUtilsLabelEXT)vkGetInstanceProcAddr(m_vkInstance, "vkCmdEndDebugUtilsLabelEXT");
        g_vkCmdInsertDebugUtilsLabelEXT = (PFN_vkCmdInsertDebugUtilsLabelEXT)vkGetInstanceProcAddr(m_vkInstance, "vkCmdInsertDebugUtilsLabelEXT");
        g_vkSetDebugUtilsObjectNameEXT  = (PFN_vkSetDebugUtilsObjectNameEXT)vkGetInstanceProcAddr(m_vkInstance, "vkSetDebugUtilsObjectNameEXT");
    }

#ifdef VK_ENABLE_TESTS
    if (strstr(Core.Params, "-vkdebug"))
    {
        m_vkDebugMessenger = vk_CreateDebugMessenger(m_vkInstance);
    }
#endif
}

// ─── DestroyD3D ──────────────────────────────────────────────────────────────

void CHW::DestroyD3D()
{
#ifdef VK_ENABLE_TESTS
    if (m_vkDebugMessenger != VK_NULL_HANDLE)
    {
        vk_DestroyDebugMessenger(m_vkInstance, m_vkDebugMessenger);
        m_vkDebugMessenger = VK_NULL_HANDLE;
    }
#endif

    if (m_vkInstance != VK_NULL_HANDLE)
    {
        vkDestroyInstance(m_vkInstance, nullptr);
        m_vkInstance = VK_NULL_HANDLE;
    }
}

// ─── CreateDevice — physical device, logical device, surface, swapchain ──────

void CHW::CreateDevice(HWND hw, bool move_window)
{
    m_hWnd        = hw;
    m_move_window = move_window;

    // Surface
    VkWin32SurfaceCreateInfoKHR sci{};
    sci.sType     = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    sci.hwnd      = m_hWnd;
    sci.hinstance = GetModuleHandle(nullptr);
    VkResult res  = vkCreateWin32SurfaceKHR(m_vkInstance, &sci, nullptr, &m_vkSurface);
    R_ASSERT2(res == VK_SUCCESS, "CHW::CreateDevice — vkCreateWin32SurfaceKHR failed");

    // Physical device
    R_ASSERT2(vk_SelectPhysicalDevice(), "CHW::CreateDevice — no suitable GPU found");
    R_ASSERT2(vk_FindQueueFamilies(),    "CHW::CreateDevice — no suitable queue families");

    // Cache device properties
    vkGetPhysicalDeviceProperties(m_vkPhysDevice,       &m_vkDevProps);
    vkGetPhysicalDeviceFeatures(m_vkPhysDevice,         &m_vkDevFeatures);
    vkGetPhysicalDeviceMemoryProperties(m_vkPhysDevice, &m_vkMemProps);
    Msg("* VK: GPU selected: %s", m_vkDevProps.deviceName);

    // Populate engine capability profile from Vulkan device properties
    Caps.Update();

    // Logical device
    float queuePriority = 1.0f;
    xr_vector<VkDeviceQueueCreateInfo> queueCIs;

    VkDeviceQueueCreateInfo gfxQCI{};
    gfxQCI.sType            = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    gfxQCI.queueFamilyIndex = m_vkGraphicsQF;
    gfxQCI.queueCount       = 1;
    gfxQCI.pQueuePriorities = &queuePriority;
    queueCIs.push_back(gfxQCI);

    if (m_vkPresentQF != m_vkGraphicsQF)
    {
        VkDeviceQueueCreateInfo preQCI = gfxQCI;
        preQCI.queueFamilyIndex = m_vkPresentQF;
        queueCIs.push_back(preQCI);
    }

    xr_vector<const char*> deviceExtensions;
    deviceExtensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    deviceExtensions.push_back(VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME); // [Phase 11] Added for optimized UI descriptor binding
    deviceExtensions.push_back(VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME); // Enables dynamic vertex stride and front face

    m_vkHasFullScreenExclusive = false;
    if (m_vkHasGetSurfaceCaps2)
    {
        uint32_t devExtCount = 0;
        vkEnumerateDeviceExtensionProperties(m_vkPhysDevice, nullptr, &devExtCount, nullptr);
        xr_vector<VkExtensionProperties> availDevExts(devExtCount);
        if (devExtCount > 0)
            vkEnumerateDeviceExtensionProperties(m_vkPhysDevice, nullptr, &devExtCount, availDevExts.data());

        for (const auto& ext : availDevExts)
        {
            if (xr_strcmp(ext.extensionName, VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME) == 0)
            {
                deviceExtensions.push_back(VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME);
                m_vkHasFullScreenExclusive = true;
                break;
            }
        }
    }

    VkPhysicalDeviceVulkan13Features features13{};
    features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    features13.dynamicRendering = VK_TRUE;
    features13.synchronization2 = VK_TRUE;

    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT extDynStateFeatures{};
    extDynStateFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT;
    extDynStateFeatures.extendedDynamicState = VK_TRUE;
    extDynStateFeatures.pNext = &features13;

    VkDeviceCreateInfo dci{};
    dci.sType                   = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.pNext                   = &extDynStateFeatures;
    dci.queueCreateInfoCount    = (uint32_t)queueCIs.size();
    dci.pQueueCreateInfos       = queueCIs.data();
    dci.enabledExtensionCount   = (uint32_t)deviceExtensions.size();
    dci.ppEnabledExtensionNames = deviceExtensions.data();
    dci.pEnabledFeatures        = &m_vkDevFeatures;

    res = vkCreateDevice(m_vkPhysDevice, &dci, nullptr, &m_vkDevice);
    R_ASSERT2(res == VK_SUCCESS, "CHW::CreateDevice — vkCreateDevice failed");

    vkGetDeviceQueue(m_vkDevice, m_vkGraphicsQF, 0, &m_vkGraphicsQueue);
    vkGetDeviceQueue(m_vkDevice, m_vkPresentQF,  0, &m_vkPresentQueue);

    // Initialize VMA Memory Allocator
    MemoryManager.Initialize(m_vkInstance, m_vkPhysDevice, m_vkDevice);

    // Pipeline cache — Increment 8.2: try to seed from a validated on-disk blob
    // from a previous session, saving the driver from recompiling every
    // pipeline from scratch on every launch.
    char pcacheFileName[128];
    vk_PipelineCacheManager::BuildCacheFileName(m_vkDevProps, pcacheFileName, sizeof(pcacheFileName));

    std::vector<uint8_t> pcacheDiskBlob;
    if (IReader* r = FS.r_open("$app_data_root$", pcacheFileName))
    {
        const size_t sz = (size_t)r->length();
        pcacheDiskBlob.resize(sz);
        r->r(pcacheDiskBlob.data(), (u32)sz);
        FS.r_close(r);

        if (!vk_PipelineCacheManager::ValidateHeader(pcacheDiskBlob.data(), pcacheDiskBlob.size(), m_vkDevProps))
        {
            Msg("* VK: on-disk pipeline cache '%s' failed header validation (stale/foreign) — discarding", pcacheFileName);
            pcacheDiskBlob.clear();
        }
        else
        {
            Msg("* VK: loaded on-disk pipeline cache '%s' (%u bytes)", pcacheFileName, (u32)pcacheDiskBlob.size());
        }
    }

    VkPipelineCacheCreateInfo pcci{};
    pcci.sType           = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    pcci.initialDataSize = pcacheDiskBlob.size();
    pcci.pInitialData    = pcacheDiskBlob.empty() ? nullptr : pcacheDiskBlob.data();
    vkCreatePipelineCache(m_vkDevice, &pcci, nullptr, &m_vkPipelineCache);

    // Initialize our Stateful Pipeline Cache Manager
    PipelineCache.Initialize(m_vkDevice, m_vkPipelineCache);

    // Initialize our Descriptor Set Ring Buffer
    DescriptorManager.Initialize(m_vkDevice, m_vkPhysDevice);

    // Command pool
    VkCommandPoolCreateInfo cpci{};
    cpci.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpci.queueFamilyIndex = m_vkGraphicsQF;
    cpci.flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    vkCreateCommandPool(m_vkDevice, &cpci, nullptr, &m_vkCmdPool);

    // Transfer pool (for deferred uploads on main thread)
    VkCommandPoolCreateInfo tpci{};
    tpci.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    tpci.queueFamilyIndex = m_vkGraphicsQF;
    tpci.flags            = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    vkCreateCommandPool(m_vkDevice, &tpci, nullptr, &m_vkTransferPool);

    // Apply window style / non-topmost / size BEFORE creating the swapchain so
    // the surface extent and DWM presentation mode match the selected screenmode.
    updateWindowProps(hw);

    // Swapchain + depth + framebuffers + sync
    vk_CreateSwapchain();
    vk_CreateDepthBuffer();
    vk_CreateFramebuffers();
    vk_CreateCommandBuffers();
    vk_CreateSyncObjects();

    // [Phase 11] Load Push Descriptor extension function
    g_vkCmdPushDescriptorSetKHR = (PFN_vkCmdPushDescriptorSetKHR)vkGetDeviceProcAddr(m_vkDevice, "vkCmdPushDescriptorSetKHR");
    R_ASSERT2(g_vkCmdPushDescriptorSetKHR, "Failed to load vkCmdPushDescriptorSetKHR!");

    // Load Vulkan 1.3 Extended Dynamic States functions
    g_vkCmdBindVertexBuffers2 = (PFN_vkCmdBindVertexBuffers2)vkGetDeviceProcAddr(m_vkDevice, "vkCmdBindVertexBuffers2");
    if (!g_vkCmdBindVertexBuffers2) g_vkCmdBindVertexBuffers2 = (PFN_vkCmdBindVertexBuffers2)vkGetDeviceProcAddr(m_vkDevice, "vkCmdBindVertexBuffers2EXT");
    R_ASSERT2(g_vkCmdBindVertexBuffers2, "Failed to load vkCmdBindVertexBuffers2");

    g_vkCmdSetFrontFace = (PFN_vkCmdSetFrontFace)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetFrontFace");
    if (!g_vkCmdSetFrontFace) g_vkCmdSetFrontFace = (PFN_vkCmdSetFrontFace)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetFrontFaceEXT");
    R_ASSERT2(g_vkCmdSetFrontFace, "Failed to load vkCmdSetFrontFace");

    g_vkCmdSetCullMode = (PFN_vkCmdSetCullMode)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetCullMode");
    if (!g_vkCmdSetCullMode) g_vkCmdSetCullMode = (PFN_vkCmdSetCullMode)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetCullModeEXT");
    R_ASSERT2(g_vkCmdSetCullMode, "Failed to load vkCmdSetCullMode");

    g_vkCmdSetDepthTestEnable = (PFN_vkCmdSetDepthTestEnable)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetDepthTestEnable");
    if (!g_vkCmdSetDepthTestEnable) g_vkCmdSetDepthTestEnable = (PFN_vkCmdSetDepthTestEnable)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetDepthTestEnableEXT");
    R_ASSERT2(g_vkCmdSetDepthTestEnable, "Failed to load vkCmdSetDepthTestEnable");

    g_vkCmdSetStencilTestEnable = (PFN_vkCmdSetStencilTestEnable)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetStencilTestEnable");
    if (!g_vkCmdSetStencilTestEnable) g_vkCmdSetStencilTestEnable = (PFN_vkCmdSetStencilTestEnable)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetStencilTestEnableEXT");
    R_ASSERT2(g_vkCmdSetStencilTestEnable, "Failed to load vkCmdSetStencilTestEnable");

    g_vkCmdSetStencilOp = (PFN_vkCmdSetStencilOp)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetStencilOp");
    if (!g_vkCmdSetStencilOp) g_vkCmdSetStencilOp = (PFN_vkCmdSetStencilOp)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetStencilOpEXT");
    R_ASSERT2(g_vkCmdSetStencilOp, "Failed to load vkCmdSetStencilOp");

    g_vkCmdSetStencilCompareMask = (PFN_vkCmdSetStencilCompareMask)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetStencilCompareMask");
    R_ASSERT2(g_vkCmdSetStencilCompareMask, "Failed to load vkCmdSetStencilCompareMask");

    g_vkCmdSetStencilWriteMask = (PFN_vkCmdSetStencilWriteMask)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetStencilWriteMask");
    R_ASSERT2(g_vkCmdSetStencilWriteMask, "Failed to load vkCmdSetStencilWriteMask");

    g_vkCmdSetStencilReference = (PFN_vkCmdSetStencilReference)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetStencilReference");
    R_ASSERT2(g_vkCmdSetStencilReference, "Failed to load vkCmdSetStencilReference");

    g_vkCmdSetDepthWriteEnable = (PFN_vkCmdSetDepthWriteEnable)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetDepthWriteEnable");
    if (!g_vkCmdSetDepthWriteEnable) g_vkCmdSetDepthWriteEnable = (PFN_vkCmdSetDepthWriteEnable)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetDepthWriteEnableEXT");
    R_ASSERT2(g_vkCmdSetDepthWriteEnable, "Failed to load vkCmdSetDepthWriteEnable");

    g_vkCmdSetDepthCompareOp = (PFN_vkCmdSetDepthCompareOp)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetDepthCompareOp");
    if (!g_vkCmdSetDepthCompareOp) g_vkCmdSetDepthCompareOp = (PFN_vkCmdSetDepthCompareOp)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetDepthCompareOpEXT");
    R_ASSERT2(g_vkCmdSetDepthCompareOp, "Failed to load vkCmdSetDepthCompareOp");

    g_vkCmdSetPrimitiveTopology = (PFN_vkCmdSetPrimitiveTopology)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetPrimitiveTopology");
    if (!g_vkCmdSetPrimitiveTopology) g_vkCmdSetPrimitiveTopology = (PFN_vkCmdSetPrimitiveTopology)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetPrimitiveTopologyEXT");
    R_ASSERT2(g_vkCmdSetPrimitiveTopology, "Failed to load vkCmdSetPrimitiveTopology");

    vk_CreateOccqPool();

#ifdef VK_ENABLE_TESTS
    int fails = vk_TestRegistry::Get().RunAll();
    if (fails > 0)
        Msg("! [VK_TEST] %d test(s) failed!", fails);
    else
        Msg("* [VK_TEST] All tests passed.");
#endif

    Msg("* VK: device created successfully");
}

// ─── CreateDevice_NoSwapchain — tool-mode boot (no swapchain / sync objects) ─
//
// Mirrors CreateDevice() exactly up to the swapchain block. Stops before:
//   vk_CreateSwapchain / vk_CreateDepthBuffer / vk_CreateFramebuffers /
//   vk_CreateCommandBuffers / vk_CreateSyncObjects
//
// Sets m_vkSCExtent to the requested dimensions so CRenderTarget allocates
// offscreen images at the correct size.  Creates a real depth buffer at that
// size via vk_CreateDepthBuffer() so CRenderTarget::pZB is valid.
// Spherical owns the swapchain; command buffers come from Spherical's frame loop.

void CHW::CreateDevice_NoSwapchain(HWND hw, bool move_window, u32 width, u32 height)
{
    m_hWnd        = hw;
    m_move_window = move_window;
    m_bToolMode   = true;

    // Surface — needed for queue-family present-support query
    VkWin32SurfaceCreateInfoKHR sci{};
    sci.sType     = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    sci.hwnd      = m_hWnd;
    sci.hinstance = GetModuleHandle(nullptr);
    VkResult res  = vkCreateWin32SurfaceKHR(m_vkInstance, &sci, nullptr, &m_vkSurface);
    R_ASSERT2(res == VK_SUCCESS, "CHW::CreateDevice_NoSwapchain — vkCreateWin32SurfaceKHR failed");

    // Physical device
    R_ASSERT2(vk_SelectPhysicalDevice(), "CHW::CreateDevice_NoSwapchain — no suitable GPU found");
    R_ASSERT2(vk_FindQueueFamilies(),    "CHW::CreateDevice_NoSwapchain — no suitable queue families");

    // Cache device properties
    vkGetPhysicalDeviceProperties(m_vkPhysDevice,       &m_vkDevProps);
    vkGetPhysicalDeviceFeatures(m_vkPhysDevice,         &m_vkDevFeatures);
    vkGetPhysicalDeviceMemoryProperties(m_vkPhysDevice, &m_vkMemProps);
    Msg("* VK (tool): GPU selected: %s", m_vkDevProps.deviceName);

    Caps.Update();

    // Logical device
    float queuePriority = 1.0f;
    xr_vector<VkDeviceQueueCreateInfo> queueCIs;

    VkDeviceQueueCreateInfo gfxQCI{};
    gfxQCI.sType            = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    gfxQCI.queueFamilyIndex = m_vkGraphicsQF;
    gfxQCI.queueCount       = 1;
    gfxQCI.pQueuePriorities = &queuePriority;
    queueCIs.push_back(gfxQCI);

    if (m_vkPresentQF != m_vkGraphicsQF)
    {
        VkDeviceQueueCreateInfo preQCI = gfxQCI;
        preQCI.queueFamilyIndex = m_vkPresentQF;
        queueCIs.push_back(preQCI);
    }

    const char* deviceExtensions[] = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
        VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME,
        VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME,
    };

    VkPhysicalDeviceVulkan13Features features13{};
    features13.sType            = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    features13.dynamicRendering = VK_TRUE;
    features13.synchronization2 = VK_TRUE;

    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT extDynStateFeatures{};
    extDynStateFeatures.sType                = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT;
    extDynStateFeatures.extendedDynamicState = VK_TRUE;
    extDynStateFeatures.pNext                = &features13;

    VkDeviceCreateInfo dci{};
    dci.sType                   = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.pNext                   = &extDynStateFeatures;
    dci.queueCreateInfoCount    = (uint32_t)queueCIs.size();
    dci.pQueueCreateInfos       = queueCIs.data();
    dci.enabledExtensionCount   = (uint32_t)std::size(deviceExtensions);
    dci.ppEnabledExtensionNames = deviceExtensions;
    dci.pEnabledFeatures        = &m_vkDevFeatures;

    res = vkCreateDevice(m_vkPhysDevice, &dci, nullptr, &m_vkDevice);
    R_ASSERT2(res == VK_SUCCESS, "CHW::CreateDevice_NoSwapchain — vkCreateDevice failed");

    vkGetDeviceQueue(m_vkDevice, m_vkGraphicsQF, 0, &m_vkGraphicsQueue);
    vkGetDeviceQueue(m_vkDevice, m_vkPresentQF,  0, &m_vkPresentQueue);

    // VMA
    MemoryManager.Initialize(m_vkInstance, m_vkPhysDevice, m_vkDevice);

    // Pipeline cache — Increment 8.2: try to seed from a validated on-disk blob
    // from a previous session, saving the driver from recompiling every
    // pipeline from scratch on every launch.
    char pcacheFileName[128];
    vk_PipelineCacheManager::BuildCacheFileName(m_vkDevProps, pcacheFileName, sizeof(pcacheFileName));

    std::vector<uint8_t> pcacheDiskBlob;
    if (IReader* r = FS.r_open("$app_data_root$", pcacheFileName))
    {
        const size_t sz = (size_t)r->length();
        pcacheDiskBlob.resize(sz);
        r->r(pcacheDiskBlob.data(), (u32)sz);
        FS.r_close(r);

        if (!vk_PipelineCacheManager::ValidateHeader(pcacheDiskBlob.data(), pcacheDiskBlob.size(), m_vkDevProps))
        {
            Msg("* VK: on-disk pipeline cache '%s' failed header validation (stale/foreign) — discarding", pcacheFileName);
            pcacheDiskBlob.clear();
        }
        else
        {
            Msg("* VK: loaded on-disk pipeline cache '%s' (%u bytes)", pcacheFileName, (u32)pcacheDiskBlob.size());
        }
    }

    VkPipelineCacheCreateInfo pcci{};
    pcci.sType           = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    pcci.initialDataSize = pcacheDiskBlob.size();
    pcci.pInitialData    = pcacheDiskBlob.empty() ? nullptr : pcacheDiskBlob.data();
    vkCreatePipelineCache(m_vkDevice, &pcci, nullptr, &m_vkPipelineCache);
    PipelineCache.Initialize(m_vkDevice, m_vkPipelineCache);

    // Descriptor manager
    DescriptorManager.Initialize(m_vkDevice, m_vkPhysDevice);

    // Command pool (used by one-shot transfer commands inside the resource manager)
    VkCommandPoolCreateInfo cpci{};
    cpci.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpci.queueFamilyIndex = m_vkGraphicsQF;
    cpci.flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    vkCreateCommandPool(m_vkDevice, &cpci, nullptr, &m_vkCmdPool);

    // Transfer pool (for deferred uploads on main thread)
    VkCommandPoolCreateInfo tpci{};
    tpci.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    tpci.queueFamilyIndex = m_vkGraphicsQF;
    tpci.flags            = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    vkCreateCommandPool(m_vkDevice, &tpci, nullptr, &m_vkTransferPool);

    // Set swapchain extent to the requested tool-mode dimensions.
    // CRenderTarget uses m_vkSCExtent to size its offscreen images.
    m_vkSCExtent = { width, height };

    // Allocate a real depth buffer at the requested dimensions so CRenderTarget::pZB
    // is valid. vk_CreateDepthBuffer() reads m_vkSCExtent internally.
    vk_CreateDepthBuffer();

    // NOTE: the following are intentionally skipped in tool mode —
    //   vk_CreateSwapchain()       — Spherical owns the swapchain
    //   vk_CreateFramebuffers()    — not needed without a swapchain render pass
    //   vk_CreateCommandBuffers()  — command buffers come from Spherical's frame loop
    //   vk_CreateSyncObjects()     — acquire/present semaphores not used in tool mode

    // Load device-level function pointers (same as CreateDevice)
    g_vkCmdPushDescriptorSetKHR = (PFN_vkCmdPushDescriptorSetKHR)vkGetDeviceProcAddr(m_vkDevice, "vkCmdPushDescriptorSetKHR");
    R_ASSERT2(g_vkCmdPushDescriptorSetKHR, "Failed to load vkCmdPushDescriptorSetKHR!");

    g_vkCmdBindVertexBuffers2 = (PFN_vkCmdBindVertexBuffers2)vkGetDeviceProcAddr(m_vkDevice, "vkCmdBindVertexBuffers2");
    if (!g_vkCmdBindVertexBuffers2) g_vkCmdBindVertexBuffers2 = (PFN_vkCmdBindVertexBuffers2)vkGetDeviceProcAddr(m_vkDevice, "vkCmdBindVertexBuffers2EXT");
    R_ASSERT2(g_vkCmdBindVertexBuffers2, "Failed to load vkCmdBindVertexBuffers2");

    g_vkCmdSetFrontFace = (PFN_vkCmdSetFrontFace)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetFrontFace");
    if (!g_vkCmdSetFrontFace) g_vkCmdSetFrontFace = (PFN_vkCmdSetFrontFace)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetFrontFaceEXT");
    R_ASSERT2(g_vkCmdSetFrontFace, "Failed to load vkCmdSetFrontFace");

    g_vkCmdSetCullMode = (PFN_vkCmdSetCullMode)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetCullMode");
    if (!g_vkCmdSetCullMode) g_vkCmdSetCullMode = (PFN_vkCmdSetCullMode)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetCullModeEXT");
    R_ASSERT2(g_vkCmdSetCullMode, "Failed to load vkCmdSetCullMode");

    g_vkCmdSetDepthTestEnable = (PFN_vkCmdSetDepthTestEnable)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetDepthTestEnable");
    if (!g_vkCmdSetDepthTestEnable) g_vkCmdSetDepthTestEnable = (PFN_vkCmdSetDepthTestEnable)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetDepthTestEnableEXT");
    R_ASSERT2(g_vkCmdSetDepthTestEnable, "Failed to load vkCmdSetDepthTestEnable");

    g_vkCmdSetStencilTestEnable = (PFN_vkCmdSetStencilTestEnable)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetStencilTestEnable");
    if (!g_vkCmdSetStencilTestEnable) g_vkCmdSetStencilTestEnable = (PFN_vkCmdSetStencilTestEnable)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetStencilTestEnableEXT");
    R_ASSERT2(g_vkCmdSetStencilTestEnable, "Failed to load vkCmdSetStencilTestEnable");

    g_vkCmdSetStencilOp = (PFN_vkCmdSetStencilOp)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetStencilOp");
    if (!g_vkCmdSetStencilOp) g_vkCmdSetStencilOp = (PFN_vkCmdSetStencilOp)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetStencilOpEXT");
    R_ASSERT2(g_vkCmdSetStencilOp, "Failed to load vkCmdSetStencilOp");

    g_vkCmdSetStencilCompareMask = (PFN_vkCmdSetStencilCompareMask)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetStencilCompareMask");
    R_ASSERT2(g_vkCmdSetStencilCompareMask, "Failed to load vkCmdSetStencilCompareMask");

    g_vkCmdSetStencilWriteMask = (PFN_vkCmdSetStencilWriteMask)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetStencilWriteMask");
    R_ASSERT2(g_vkCmdSetStencilWriteMask, "Failed to load vkCmdSetStencilWriteMask");

    g_vkCmdSetStencilReference = (PFN_vkCmdSetStencilReference)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetStencilReference");
    R_ASSERT2(g_vkCmdSetStencilReference, "Failed to load vkCmdSetStencilReference");

    g_vkCmdSetDepthWriteEnable = (PFN_vkCmdSetDepthWriteEnable)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetDepthWriteEnable");
    if (!g_vkCmdSetDepthWriteEnable) g_vkCmdSetDepthWriteEnable = (PFN_vkCmdSetDepthWriteEnable)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetDepthWriteEnableEXT");
    R_ASSERT2(g_vkCmdSetDepthWriteEnable, "Failed to load vkCmdSetDepthWriteEnable");

    g_vkCmdSetDepthCompareOp = (PFN_vkCmdSetDepthCompareOp)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetDepthCompareOp");
    if (!g_vkCmdSetDepthCompareOp) g_vkCmdSetDepthCompareOp = (PFN_vkCmdSetDepthCompareOp)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetDepthCompareOpEXT");
    R_ASSERT2(g_vkCmdSetDepthCompareOp, "Failed to load vkCmdSetDepthCompareOp");

    g_vkCmdSetPrimitiveTopology = (PFN_vkCmdSetPrimitiveTopology)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetPrimitiveTopology");
    if (!g_vkCmdSetPrimitiveTopology) g_vkCmdSetPrimitiveTopology = (PFN_vkCmdSetPrimitiveTopology)vkGetDeviceProcAddr(m_vkDevice, "vkCmdSetPrimitiveTopologyEXT");
    R_ASSERT2(g_vkCmdSetPrimitiveTopology, "Failed to load vkCmdSetPrimitiveTopology");

    vk_CreateOccqPool();

#ifdef VK_ENABLE_TESTS
    int fails = vk_TestRegistry::Get().RunAll();
    if (fails > 0)
        Msg("! [VK_TEST] %d test(s) failed!", fails);
    else
        Msg("* [VK_TEST] All tests passed.");
#endif

    Msg("* VK (tool): device created successfully (no swapchain)");
}

// ─── DestroyDevice ───────────────────────────────────────────────────────────

void CHW::DestroyDevice()
{
    if (m_vkDevice == VK_NULL_HANDLE) return;

    vkDeviceWaitIdle(m_vkDevice);

    // Drain ALL deferred transfers (and their cleanup lambdas) before we tear
    // down the transfer pool / VMA allocator. Loop because some cleanups
    // (vk_DestroyBuffer) re-enqueue into m_pendingTransfers; keep flushing
    // until the queue is genuinely empty, or those buffers leak (VUID-05137).
    while (true)
    {
        {
            std::lock_guard<std::mutex> lock(m_TransferMutex);
            if (m_pendingTransfers.empty()) break;
        }
        FlushDeferredTransfers();   // must run while m_vkTransferPool is still alive
    }
    // Destroy command pools to release references to images BEFORE the images are destroyed
    if (m_vkCmdPool != VK_NULL_HANDLE)
    { vkDestroyCommandPool(m_vkDevice, m_vkCmdPool, nullptr); m_vkCmdPool = VK_NULL_HANDLE; }
    if (m_vkTransferPool != VK_NULL_HANDLE)
    {
        vkDestroyCommandPool(m_vkDevice, m_vkTransferPool, nullptr);
        m_vkTransferPool = VK_NULL_HANDLE;
    }
    for (size_t i = 0; i < m_vkGBufferWorkerPools.size(); ++i)
    {
        for (uint32_t w = 0; w < VK_GBUFFER_WORKERS; ++w)
        {
            if (m_vkGBufferWorkerPools[i][w] != VK_NULL_HANDLE)
            {
                vkDestroyCommandPool(m_vkDevice, m_vkGBufferWorkerPools[i][w], nullptr);
                m_vkGBufferWorkerPools[i][w] = VK_NULL_HANDLE;
            }
        }
    }
    m_vkGBufferWorkerPools.clear();
    m_vkGBufferWorkerSecondary.clear();

    for (size_t i = 0; i < m_vkGBufferDynWorkerPools.size(); ++i)
    {
        for (uint32_t w = 0; w < VK_GBUFFER_WORKERS; ++w)
        {
            if (m_vkGBufferDynWorkerPools[i][w] != VK_NULL_HANDLE)
            {
                vkDestroyCommandPool(m_vkDevice, m_vkGBufferDynWorkerPools[i][w], nullptr);
                m_vkGBufferDynWorkerPools[i][w] = VK_NULL_HANDLE;
            }
        }
    }
    m_vkGBufferDynWorkerPools.clear();
    m_vkGBufferDynWorkerSecondary.clear();

    for (size_t i = 0; i < m_vkShadowWorkerPools.size(); ++i)
    {
        for (uint32_t c = 0; c < VK_SMAP_MAX_CASCADES; ++c)
        {
            for (uint32_t w = 0; w < VK_GBUFFER_WORKERS; ++w)
            {
                if (m_vkShadowWorkerPools[i][c][w] != VK_NULL_HANDLE)
                {
                    vkDestroyCommandPool(m_vkDevice, m_vkShadowWorkerPools[i][c][w], nullptr);
                    m_vkShadowWorkerPools[i][c][w] = VK_NULL_HANDLE;
                }
            }
        }
    }
    m_vkShadowWorkerPools.clear();
    m_vkShadowWorkerSecondary.clear();

    for (size_t i = 0; i < m_vkSpotShadowWorkerPools.size(); ++i)
    {
        for (uint32_t w = 0; w < VK_GBUFFER_WORKERS; ++w)
        {
            if (m_vkSpotShadowWorkerPools[i][w] != VK_NULL_HANDLE)
            {
                vkDestroyCommandPool(m_vkDevice, m_vkSpotShadowWorkerPools[i][w], nullptr);
                m_vkSpotShadowWorkerPools[i][w] = VK_NULL_HANDLE;
            }
        }
    }
    m_vkSpotShadowWorkerPools.clear();
    m_vkSpotShadowWorkerSecondary.clear();

    void vk_Texture_Cleanup();
    vk_Texture_Cleanup();

    vk_DestroyOccqPool();
    vk_DestroySyncObjects();
    vk_DestroyFramebuffers();
    vk_DestroyDepthBuffer();
    vk_DestroySwapchain();

    // Increment 8.2: persist the compiled pipeline cache for next launch.
    // Must run before PipelineCache.Destroy() and before vkDestroyDevice()
    // while m_vkDevice/m_vkPipelineCache are both still valid.
    {
        std::vector<uint8_t> pcacheBlob;
        if (PipelineCache.GetCacheData(pcacheBlob) && !pcacheBlob.empty())
        {
            char pcacheFileName[128];
            vk_PipelineCacheManager::BuildCacheFileName(m_vkDevProps, pcacheFileName, sizeof(pcacheFileName));

            if (IWriter* w = FS.w_open("$app_data_root$", pcacheFileName))
            {
                w->w(pcacheBlob.data(), (u32)pcacheBlob.size());
                FS.w_close(w);
                Msg("* VK: saved pipeline cache '%s' (%u bytes)", pcacheFileName, (u32)pcacheBlob.size());
            }
        }
    }

    // Clean up Pipeline Cache Manager
    PipelineCache.Destroy();

    // Clean up Descriptor Manager
    DescriptorManager.Destroy();

    if (m_vkPipelineCache != VK_NULL_HANDLE)
    { vkDestroyPipelineCache(m_vkDevice, m_vkPipelineCache, nullptr); m_vkPipelineCache = VK_NULL_HANDLE; }

    // Clean up VMA Allocator before device destruction
    MemoryManager.Destroy();

    vkDestroyDevice(m_vkDevice, nullptr);  m_vkDevice = VK_NULL_HANDLE;

    if (m_vkSurface != VK_NULL_HANDLE)
    { vkDestroySurfaceKHR(m_vkInstance, m_vkSurface, nullptr); m_vkSurface = VK_NULL_HANDLE; }

    DestroyD3D();
}

// ─── Reset — recreate swapchain on resolution/fullscreen change ───────────────

void CHW::Reset(HWND hw)
{
    m_hWnd = hw;
    updateWindowProps(hw);
    vk_RecreateSwapchain();
}

// ─── selectResolution / selectDepthStencil / etc. ────────────────────────────
// These are called by the engine's resolution-selection UI.
// VK equivalents query VkSurfaceCapabilitiesKHR instead of D3D formats.

void CHW::selectResolution(u32& dwWidth, u32& dwHeight, BOOL bWindowed)
{
    if (m_vkPhysDevice == VK_NULL_HANDLE) { dwWidth = 1920; dwHeight = 1080; return; }
    VkSurfaceCapabilitiesKHR caps{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_vkPhysDevice, m_vkSurface, &caps);
    dwWidth  = caps.currentExtent.width;
    dwHeight = caps.currentExtent.height;
}

D3DFORMAT CHW::selectDepthStencil(D3DFORMAT) { return D3DFMT_D24S8; } // stub — VK uses VkFormat
u32       CHW::selectPresentInterval()        { return 0; }
u32       CHW::selectGPU()                    { return 0; }
u32       CHW::selectRefresh(u32, u32, D3DFORMAT) { return 0; }
BOOL      CHW::support(D3DFORMAT, DWORD, DWORD)   { return TRUE; }

extern u32 g_screenmode;
extern void GetMonitorResolution(u32& horizontal, u32& vertical);
extern void GetMonitorPosition(int& x, int& y);

void CHW::updateWindowProps(HWND hw)
{
    if (!m_move_window || !hw) return;

    BOOL bWindowed = (g_screenmode != 2);

    if (bWindowed)
    {
        u32 dwWindowStyle = 0;
        if (g_screenmode == 1)
        {
            dwWindowStyle |= WS_POPUP | WS_VISIBLE;
        }
        else
        {
            dwWindowStyle |= WS_BORDER | WS_OVERLAPPEDWINDOW;
            if (!Core.ParamsData.test(ECoreParams::no_dialog_header))
                dwWindowStyle |= WS_DLGFRAME | WS_SYSMENU | WS_MINIMIZEBOX;
        }

        SetWindowLongPtr(hw, GWL_STYLE, dwWindowStyle);

        // Explicitly strip WS_EX_TOPMOST (set by CreateWindowEx on boot or by fullscreen mode)
        // so borderless/windowed behaves as a true DWM-composited window.
        LONG_PTR exStyle = GetWindowLongPtr(hw, GWL_EXSTYLE);
        if (exStyle & WS_EX_TOPMOST)
            SetWindowLongPtr(hw, GWL_EXSTYLE, exStyle & ~WS_EX_TOPMOST);

        u32 monW, monH;
        GetMonitorResolution(monW, monH);
        int monX, monY;
        GetMonitorPosition(monX, monY);

        if (psCurrentVidMode[0] == 0 || psCurrentVidMode[1] == 0)
            GetMonitorResolution(psCurrentVidMode[0], psCurrentVidMode[1]);

        LONG res_width = g_screenmode == 0 ? psCurrentVidMode[0] : monW;
        LONG res_height = g_screenmode == 0 ? psCurrentVidMode[1] : monH;

        RECT m_rcWindowBounds = { 0, 0, res_width, res_height };
        AdjustWindowRect(&m_rcWindowBounds, dwWindowStyle, FALSE);

        LONG w = m_rcWindowBounds.right - m_rcWindowBounds.left;
        LONG h = m_rcWindowBounds.bottom - m_rcWindowBounds.top;

        if (strstr(Core.Params, "-verify_settings_menu"))
            Msg("VERIFY_SETTINGS_MENU: CHW::updateWindowProps - Windowed. psCurrentVidMode=%dx%d, res_width=%d, res_height=%d, SetWindowPos(w=%d, h=%d)",
                psCurrentVidMode[0], psCurrentVidMode[1], res_width, res_height, w, h);

        SetWindowPos(hw,
            HWND_NOTOPMOST,
            monX + (LONG(monW) - w) / 2,
            monY + (LONG(monH) - h) / 2,
            w,
            h,
            SWP_SHOWWINDOW | SWP_NOCOPYBITS | SWP_FRAMECHANGED);
    }
    else
    {
        // Fullscreen: do NOT set WS_EX_TOPMOST / HWND_TOPMOST — pinning topmost
        // blocks Alt-Tab and other windows from appearing over the game when focus is lost.
        SetWindowLongPtr(hw, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        LONG_PTR exStyle = GetWindowLongPtr(hw, GWL_EXSTYLE);
        if (exStyle & WS_EX_TOPMOST)
            SetWindowLongPtr(hw, GWL_EXSTYLE, exStyle & ~WS_EX_TOPMOST);

        u32 monW, monH;
        GetMonitorResolution(monW, monH);
        int monX, monY;
        GetMonitorPosition(monX, monY);

        SetWindowPos(hw, HWND_NOTOPMOST,
            monX, monY, monW, monH,
            SWP_SHOWWINDOW | SWP_NOCOPYBITS | SWP_FRAMECHANGED);
    }

    ShowCursor(FALSE);
    SetForegroundWindow(hw);

    RECT winRect;
    GetClientRect(hw, &winRect);
    MapWindowPoints(hw, nullptr, reinterpret_cast<LPPOINT>(&winRect), 2);
    ClipCursor(&winRect);
}

// ─── Private helpers ──────────────────────────────────────────────────────────

bool CHW::vk_SelectPhysicalDevice()
{
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(m_vkInstance, &count, nullptr);
    if (count == 0) return false;

    xr_vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(m_vkInstance, &count, devices.data());

    // Prefer discrete GPU
    for (auto& d : devices)
    {
        VkPhysicalDeviceProperties p{};
        vkGetPhysicalDeviceProperties(d, &p);
        if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
        { m_vkPhysDevice = d; return true; }
    }
    // Fallback: first available
    m_vkPhysDevice = devices[0];
    return true;
}

bool CHW::vk_FindQueueFamilies()
{
    uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(m_vkPhysDevice, &count, nullptr);
    xr_vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(m_vkPhysDevice, &count, families.data());

    for (uint32_t i = 0; i < count; ++i)
    {
        if (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)
            m_vkGraphicsQF = i;

        VkBool32 presentSupport = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(m_vkPhysDevice, i, m_vkSurface, &presentSupport);
        if (presentSupport)
            m_vkPresentQF = i;

        if (m_vkGraphicsQF != UINT32_MAX && m_vkPresentQF != UINT32_MAX)
            return true;
    }
    return false;
}

bool CHW::vk_SelectSurfaceFormat(VkSurfaceFormatKHR& outFmt) const
{
    uint32_t count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(m_vkPhysDevice, m_vkSurface, &count, nullptr);
    xr_vector<VkSurfaceFormatKHR> formats(count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(m_vkPhysDevice, m_vkSurface, &count, formats.data());

    for (auto& f : formats)
        if (f.format == VK_FORMAT_B8G8R8A8_UNORM && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
        { outFmt = f; return true; }

    outFmt = formats[0];
    return true;
}

VkResult CHW::PresentQueue(const VkPresentInfoKHR* pPresentInfo)
{
    std::lock_guard<std::mutex> lock(m_QueueLock);
    return vkQueuePresentKHR(m_vkPresentQueue, pPresentInfo);
}

VkPresentModeKHR CHW::vk_SelectPresentMode() const
{
    uint32_t count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(m_vkPhysDevice, m_vkSurface, &count, nullptr);
    xr_vector<VkPresentModeKHR> modes(count);
    vkGetPhysicalDeviceSurfacePresentModesKHR(m_vkPhysDevice, m_vkSurface, &count, modes.data());

    Msg("  VK present: vsync=%d, supported modes:", psDeviceFlags.test(rsVSync) ? 1 : 0);
    for (auto& m : modes) Msg("    mode %d", (int)m);

    // If V-Sync is disabled in the game options, prefer IMMEDIATE for uncapped framerate
    if (!psDeviceFlags.test(rsVSync))
    {
        for (auto& m : modes)
            if (m == VK_PRESENT_MODE_IMMEDIATE_KHR) { Msg("  VK present: IMMEDIATE"); return m; }
    }

    for (auto& m : modes)
        if (m == VK_PRESENT_MODE_MAILBOX_KHR) { Msg("  VK present: MAILBOX"); return m; } // triple-buffer if available

    Msg("  VK present: FIFO (vsync)");
    return VK_PRESENT_MODE_FIFO_KHR; // guaranteed to be present
}

VkExtent2D CHW::vk_SelectSwapExtent(const VkSurfaceCapabilitiesKHR& caps) const
{
    if (caps.currentExtent.width != UINT32_MAX)
    {
        if (strstr(Core.Params, "-verify_settings_menu"))
            Msg("VERIFY_SETTINGS_MENU: CHW::vk_SelectSwapExtent - caps.currentExtent != UINT32_MAX, returning %dx%d", caps.currentExtent.width, caps.currentExtent.height);
        return caps.currentExtent;
    }

    RECT r{};
    GetClientRect(m_hWnd, &r);

    if (strstr(Core.Params, "-verify_settings_menu"))
        Msg("VERIFY_SETTINGS_MENU: CHW::vk_SelectSwapExtent - caps.currentExtent == UINT32_MAX, GetClientRect returned %dx%d", r.right - r.left, r.bottom - r.top);
    VkExtent2D ext { (uint32_t)(r.right - r.left), (uint32_t)(r.bottom - r.top) };
    ext.width  = std::clamp(ext.width,  caps.minImageExtent.width,  caps.maxImageExtent.width);
    ext.height = std::clamp(ext.height, caps.minImageExtent.height, caps.maxImageExtent.height);
    return ext;
}
/*
// Inside CHW::CreateDevice(HWND hWnd, ...)

VkWin32SurfaceCreateInfoKHR surfaceInfo{};
surfaceInfo.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
surfaceInfo.hwnd  = hWnd;
surfaceInfo.hinstance = GetModuleHandle(nullptr);

VkResult res = vkCreateWin32SurfaceKHR(m_vkInstance, &surfaceInfo, nullptr, &m_vkSurface);
R_ASSERT2(res == VK_SUCCESS, "Vulkan: Failed to attach native Win32 window surface.");

*/

// ─── Swapchain ────────────────────────────────────────────────────────────────

void CHW::vk_CreateSwapchain()
{
    VkSurfaceCapabilitiesKHR caps{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_vkPhysDevice, m_vkSurface, &caps);

    VkSurfaceFormatKHR fmt{};
    vk_SelectSurfaceFormat(fmt);
    m_vkSCFormat     = fmt.format;
    m_vkSCColorSpace = fmt.colorSpace;
    m_vkPresentMode  = vk_SelectPresentMode();
    m_vkSCExtent     = vk_SelectSwapExtent(caps);
    m_vkSCImageCount = std::clamp(caps.minImageCount + 1,
                                  caps.minImageCount,
                                  caps.maxImageCount > 0 ? caps.maxImageCount : UINT32_MAX);

    VkSwapchainCreateInfoKHR scci{};
    scci.sType            = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    scci.surface          = m_vkSurface;
    scci.minImageCount    = m_vkSCImageCount;
    scci.imageFormat      = m_vkSCFormat;
    scci.imageColorSpace  = m_vkSCColorSpace;
    scci.imageExtent      = m_vkSCExtent;
    scci.imageArrayLayers = 1;
    scci.imageUsage       = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    scci.preTransform     = caps.currentTransform;
    scci.compositeAlpha   = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    scci.presentMode      = m_vkPresentMode;
    scci.clipped          = VK_TRUE;

    VkSurfaceFullScreenExclusiveInfoEXT fseInfo{};
    if (m_vkHasFullScreenExclusive)
    {
        fseInfo.sType = VK_STRUCTURE_TYPE_SURFACE_FULL_SCREEN_EXCLUSIVE_INFO_EXT;
        fseInfo.fullScreenExclusive = (g_screenmode != 2)
            ? VK_FULL_SCREEN_EXCLUSIVE_DISALLOWED_EXT
            : VK_FULL_SCREEN_EXCLUSIVE_DEFAULT_EXT;
        scci.pNext = &fseInfo;
    }

    uint32_t qfIndices[] = { m_vkGraphicsQF, m_vkPresentQF };
    if (m_vkGraphicsQF != m_vkPresentQF)
    {
        scci.imageSharingMode      = VK_SHARING_MODE_CONCURRENT;
        scci.queueFamilyIndexCount = 2;
        scci.pQueueFamilyIndices   = qfIndices;
    }
    else
    {
        scci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }

    VkResult res = vkCreateSwapchainKHR(m_vkDevice, &scci, nullptr, &m_vkSwapchain);
    R_ASSERT2(res == VK_SUCCESS, "vk_CreateSwapchain failed");

    // Retrieve images
    vkGetSwapchainImagesKHR(m_vkDevice, m_vkSwapchain, &m_vkSCImageCount, nullptr);
    m_vkSCImages.resize(m_vkSCImageCount);
    vkGetSwapchainImagesKHR(m_vkDevice, m_vkSwapchain, &m_vkSCImageCount, m_vkSCImages.data());

    // Create image views
    m_vkSCImageViews.resize(m_vkSCImageCount);
    for (uint32_t i = 0; i < m_vkSCImageCount; ++i)
    {
        VkImageViewCreateInfo ivci{};
        ivci.sType                           = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        ivci.image                           = m_vkSCImages[i];
        ivci.viewType                        = VK_IMAGE_VIEW_TYPE_2D;
        ivci.format                          = m_vkSCFormat;
        ivci.components                      = { VK_COMPONENT_SWIZZLE_IDENTITY };
        ivci.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
        ivci.subresourceRange.baseMipLevel   = 0;
        ivci.subresourceRange.levelCount     = 1;
        ivci.subresourceRange.baseArrayLayer = 0;
        ivci.subresourceRange.layerCount     = 1;
        vkCreateImageView(m_vkDevice, &ivci, nullptr, &m_vkSCImageViews[i]);

        string64 imgName;
        xr_sprintf(imgName, "Swapchain Image #%u", i);
        vk_SetDebugName(m_vkDevice, VK_OBJECT_TYPE_IMAGE, (uint64_t)m_vkSCImages[i], imgName);
        string64 viewName;
        xr_sprintf(viewName, "Swapchain ImageView #%u", i);
        vk_SetDebugName(m_vkDevice, VK_OBJECT_TYPE_IMAGE_VIEW, (uint64_t)m_vkSCImageViews[i], viewName);
    }

    // Create render finished semaphores (one per swapchain image)
    m_vkRenderFinished.resize(m_vkSCImageCount);
    VkSemaphoreCreateInfo sci{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    for (uint32_t i = 0; i < m_vkSCImageCount; ++i)
    {
        vkCreateSemaphore(m_vkDevice, &sci, nullptr, &m_vkRenderFinished[i]);
    }

    vk_CreateLastFrameImage();
}

void CHW::vk_DestroySwapchain()
{
    vk_DestroyLastFrameImage();

    for (auto& sem : m_vkRenderFinished)
        if (sem != VK_NULL_HANDLE) vkDestroySemaphore(m_vkDevice, sem, nullptr);
    m_vkRenderFinished.clear();

    for (auto& iv : m_vkSCImageViews)
        if (iv != VK_NULL_HANDLE) vkDestroyImageView(m_vkDevice, iv, nullptr);
    m_vkSCImageViews.clear();
    m_vkSCImages.clear();

    if (m_vkSwapchain != VK_NULL_HANDLE)
    { vkDestroySwapchainKHR(m_vkDevice, m_vkSwapchain, nullptr); m_vkSwapchain = VK_NULL_HANDLE; }

    g_vkDescriptorEpoch.fetch_add(1, std::memory_order_relaxed);
}

void CHW::vk_RecreateSwapchain()
{
    if (m_hWnd && IsIconic(m_hWnd))
        return;

    VkSurfaceCapabilitiesKHR caps{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_vkPhysDevice, m_vkSurface, &caps);
    if (caps.currentExtent.width == 0 || caps.currentExtent.height == 0)
        return;

    vkDeviceWaitIdle(m_vkDevice);
    vk_DestroyFramebuffers();
    vk_DestroyDepthBuffer();
    vk_DestroySwapchain();
    vk_CreateSwapchain();
    vk_CreateDepthBuffer();
    if (m_vkRenderPass != VK_NULL_HANDLE) // only rebuild if CRender has created the render pass
        vk_CreateFramebuffers();

    // Ensure CRenderTarget refreshes its depth buffer handles (pZB) which were just destroyed and recreated.
    CRender* render = (CRender*)::Render;
    if (render && render->Target)
        render->Target->reset_end();
}

// ─── Last-frame capture image (screenshots & save thumbnails) ─────────────────

void CHW::vk_CreateLastFrameImage()
{
    vk_DestroyLastFrameImage();

    if (m_bToolMode || m_vkDevice == VK_NULL_HANDLE)
        return;
    if (m_vkSCExtent.width == 0 || m_vkSCExtent.height == 0 || m_vkSCFormat == VK_FORMAT_UNDEFINED)
        return;

    VkImageCreateInfo ici{};
    ici.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType     = VK_IMAGE_TYPE_2D;
    ici.format        = m_vkSCFormat;
    ici.extent        = { m_vkSCExtent.width, m_vkSCExtent.height, 1 };
    ici.mipLevels     = 1;
    ici.arrayLayers   = 1;
    ici.samples       = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling        = VK_IMAGE_TILING_OPTIMAL;
    ici.usage         = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    ici.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    if (vkCreateImage(m_vkDevice, &ici, nullptr, &m_vkLastFrameImage) != VK_SUCCESS)
    {
        m_vkLastFrameImage = VK_NULL_HANDLE;
        return;
    }

    VkMemoryRequirements mr{};
    vkGetImageMemoryRequirements(m_vkDevice, m_vkLastFrameImage, &mr);

    VkMemoryAllocateInfo mai{};
    mai.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize  = mr.size;
    mai.memoryTypeIndex = vk_FindMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    if (vkAllocateMemory(m_vkDevice, &mai, nullptr, &m_vkLastFrameMemory) != VK_SUCCESS)
    {
        vkDestroyImage(m_vkDevice, m_vkLastFrameImage, nullptr);
        m_vkLastFrameImage  = VK_NULL_HANDLE;
        m_vkLastFrameMemory = VK_NULL_HANDLE;
        return;
    }

    vkBindImageMemory(m_vkDevice, m_vkLastFrameImage, m_vkLastFrameMemory, 0);

    m_vkLastFrameExtent = m_vkSCExtent;
    m_vkLastFrameFormat = m_vkSCFormat;
    m_vkLastFrameLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    m_vkHasLastFrame    = false;

    vk_SetDebugName(m_vkDevice, VK_OBJECT_TYPE_IMAGE, (uint64_t)m_vkLastFrameImage, "LastFrame Capture Image");
}

void CHW::vk_DestroyLastFrameImage()
{
    if (m_vkLastFrameImage != VK_NULL_HANDLE)
    {
        vkDestroyImage(m_vkDevice, m_vkLastFrameImage, nullptr);
        m_vkLastFrameImage = VK_NULL_HANDLE;
    }
    if (m_vkLastFrameMemory != VK_NULL_HANDLE)
    {
        vkFreeMemory(m_vkDevice, m_vkLastFrameMemory, nullptr);
        m_vkLastFrameMemory = VK_NULL_HANDLE;
    }
    m_vkLastFrameExtent = {};
    m_vkLastFrameFormat = VK_FORMAT_UNDEFINED;
    m_vkLastFrameLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    m_vkHasLastFrame    = false;
}

bool CHW::vk_ReadbackLastFrame(xr_vector<u32>& outBGRA, u32& outW, u32& outH)
{
    outBGRA.clear();
    outW = 0;
    outH = 0;

    if (m_vkDevice == VK_NULL_HANDLE || m_vkLastFrameImage == VK_NULL_HANDLE || !m_vkHasLastFrame)
        return false;

    const u32 w = m_vkLastFrameExtent.width;
    const u32 h = m_vkLastFrameExtent.height;
    if (w == 0 || h == 0)
        return false;

    // Ensure the last submitted frame's copy into m_vkLastFrameImage has completed.
    vkDeviceWaitIdle(m_vkDevice);

    const VkDeviceSize byteSize = (VkDeviceSize)w * (VkDeviceSize)h * 4;

    VkBuffer stagingBuf = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem = VK_NULL_HANDLE;

    VkBufferCreateInfo bci{};
    bci.sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size        = byteSize;
    bci.usage       = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(m_vkDevice, &bci, nullptr, &stagingBuf) != VK_SUCCESS)
        return false;

    VkMemoryRequirements mr{};
    vkGetBufferMemoryRequirements(m_vkDevice, stagingBuf, &mr);

    VkMemoryAllocateInfo mai{};
    mai.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize  = mr.size;
    mai.memoryTypeIndex = vk_FindMemoryType(mr.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

    if (vkAllocateMemory(m_vkDevice, &mai, nullptr, &stagingMem) != VK_SUCCESS)
    {
        vkDestroyBuffer(m_vkDevice, stagingBuf, nullptr);
        return false;
    }
    vkBindBufferMemory(m_vkDevice, stagingBuf, stagingMem, 0);

    VkCommandBufferAllocateInfo cbai{};
    cbai.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool        = m_vkTransferPool;
    cbai.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1;

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (vkAllocateCommandBuffers(m_vkDevice, &cbai, &cmd) != VK_SUCCESS)
    {
        vkDestroyBuffer(m_vkDevice, stagingBuf, nullptr);
        vkFreeMemory(m_vkDevice, stagingMem, nullptr);
        return false;
    }

    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);

    // Transition m_vkLastFrameImage -> TRANSFER_SRC_OPTIMAL
    VkImageMemoryBarrier toSrc{};
    toSrc.sType                           = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    toSrc.srcAccessMask                   = VK_ACCESS_TRANSFER_WRITE_BIT;
    toSrc.dstAccessMask                   = VK_ACCESS_TRANSFER_READ_BIT;
    toSrc.oldLayout                       = m_vkLastFrameLayout;
    toSrc.newLayout                       = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toSrc.srcQueueFamilyIndex             = VK_QUEUE_FAMILY_IGNORED;
    toSrc.dstQueueFamilyIndex             = VK_QUEUE_FAMILY_IGNORED;
    toSrc.image                           = m_vkLastFrameImage;
    toSrc.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
    toSrc.subresourceRange.levelCount     = 1;
    toSrc.subresourceRange.layerCount     = 1;
    vkCmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &toSrc);

    VkBufferImageCopy region{};
    region.bufferOffset                    = 0;
    region.bufferRowLength                 = 0;
    region.bufferImageHeight               = 0;
    region.imageSubresource.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.mipLevel       = 0;
    region.imageSubresource.baseArrayLayer = 0;
    region.imageSubresource.layerCount     = 1;
    region.imageOffset                     = { 0, 0, 0 };
    region.imageExtent                     = { w, h, 1 };
    vkCmdCopyImageToBuffer(cmd, m_vkLastFrameImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, stagingBuf, 1, &region);

    // Transition m_vkLastFrameImage back -> TRANSFER_DST_OPTIMAL
    VkImageMemoryBarrier toDst = toSrc;
    toDst.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    toDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toDst.oldLayout     = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toDst.newLayout     = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    vkCmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &toDst);

    vkEndCommandBuffer(cmd);

    VkSubmitInfo si{};
    si.sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers    = &cmd;
    VkResult res = SubmitQueueAndWait(1, &si);

    vkFreeCommandBuffers(m_vkDevice, m_vkTransferPool, 1, &cmd);
    m_vkLastFrameLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;

    bool ok = false;
    if (res == VK_SUCCESS)
    {
        void* mapped = nullptr;
        if (vkMapMemory(m_vkDevice, stagingMem, 0, byteSize, 0, &mapped) == VK_SUCCESS && mapped)
        {
            const size_t count = (size_t)w * (size_t)h;
            outBGRA.resize(count);
            const u32* src = static_cast<const u32*>(mapped);
            const bool isRGBA = (m_vkLastFrameFormat == VK_FORMAT_R8G8B8A8_UNORM ||
                                 m_vkLastFrameFormat == VK_FORMAT_R8G8B8A8_SRGB);
            if (isRGBA)
            {
                for (size_t i = 0; i < count; ++i)
                {
                    const u32 p = src[i];
                    const u32 r = (p & 0x000000FFu);
                    const u32 g = (p & 0x0000FF00u);
                    const u32 b = (p & 0x00FF0000u) >> 16;
                    outBGRA[i] = 0xFF000000u | (r << 16) | g | b;
                }
            }
            else
            {
                for (size_t i = 0; i < count; ++i)
                    outBGRA[i] = src[i] | 0xFF000000u;
            }
            vkUnmapMemory(m_vkDevice, stagingMem);
            outW = w;
            outH = h;
            ok = true;
        }
    }

    vkDestroyBuffer(m_vkDevice, stagingBuf, nullptr);
    vkFreeMemory(m_vkDevice, stagingMem, nullptr);
    return ok;
}

// ─── Depth buffer ─────────────────────────────────────────────────────────────

void CHW::vk_CreateDepthBuffer()
{
    m_vkDepthFormat = vk_GetDepthFormat();

    VkImageCreateInfo ici{};
    ici.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType     = VK_IMAGE_TYPE_2D;
    ici.format        = m_vkDepthFormat;
    ici.extent        = { m_vkSCExtent.width, m_vkSCExtent.height, 1 };
    ici.mipLevels     = 1;
    ici.arrayLayers   = 1;
    ici.samples       = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling        = VK_IMAGE_TILING_OPTIMAL;
    ici.usage         = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    ici.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    CHK_VK(vkCreateImage(m_vkDevice, &ici, nullptr, &m_vkDepthImage));

    VkMemoryRequirements mr{};
    vkGetImageMemoryRequirements(m_vkDevice, m_vkDepthImage, &mr);
    VkMemoryAllocateInfo mai{};
    mai.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize  = mr.size;
    mai.memoryTypeIndex = vk_FindMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    CHK_VK(vkAllocateMemory(m_vkDevice, &mai, nullptr, &m_vkDepthMemory));
    CHK_VK(vkBindImageMemory(m_vkDevice, m_vkDepthImage, m_vkDepthMemory, 0));

    VkImageViewCreateInfo ivci{};
    ivci.sType                           = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    ivci.image                           = m_vkDepthImage;
    ivci.viewType                        = VK_IMAGE_VIEW_TYPE_2D;
    ivci.format                          = m_vkDepthFormat;
    ivci.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    ivci.subresourceRange.levelCount     = 1;
    ivci.subresourceRange.layerCount     = 1;
    CHK_VK(vkCreateImageView(m_vkDevice, &ivci, nullptr, &m_vkDepthView));

    vk_SetDebugName(m_vkDevice, VK_OBJECT_TYPE_IMAGE, (uint64_t)m_vkDepthImage, "Primary Depth Buffer (pZB)");
    vk_SetDebugName(m_vkDevice, VK_OBJECT_TYPE_IMAGE_VIEW, (uint64_t)m_vkDepthView, "Primary Depth View (pZB)");
}

void CHW::vk_DestroyDepthBuffer()
{
    if (m_vkDepthView   != VK_NULL_HANDLE) { vkDestroyImageView(m_vkDevice,  m_vkDepthView,   nullptr); m_vkDepthView   = VK_NULL_HANDLE; }
    if (m_vkDepthImage  != VK_NULL_HANDLE) { vkDestroyImage(m_vkDevice,      m_vkDepthImage,  nullptr); m_vkDepthImage  = VK_NULL_HANDLE; }
    if (m_vkDepthMemory != VK_NULL_HANDLE) { vkFreeMemory(m_vkDevice,        m_vkDepthMemory, nullptr); m_vkDepthMemory = VK_NULL_HANDLE; }

    g_vkDescriptorEpoch.fetch_add(1, std::memory_order_relaxed);
}

// ─── Framebuffers (stubs — need render pass to be created first by CRender) ──

void CHW::vk_CreateFramebuffers()  { /* populated by CRender after render pass creation */ }
void CHW::vk_DestroyFramebuffers()
{
    for (auto& fb : m_vkFramebuffers)
        if (fb != VK_NULL_HANDLE) vkDestroyFramebuffer(m_vkDevice, fb, nullptr);
    m_vkFramebuffers.clear();
}

// ─── Command buffers ──────────────────────────────────────────────────────────

void CHW::vk_CreateCommandBuffers()
{
    m_vkCmdBuffers.resize(MAX_FRAMES_IN_FLIGHT);
    VkCommandBufferAllocateInfo ai{};
    ai.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool        = m_vkCmdPool;
    ai.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = MAX_FRAMES_IN_FLIGHT;
    vkAllocateCommandBuffers(m_vkDevice, &ai, m_vkCmdBuffers.data());

    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i)
    {
        string64 cmdName;
        xr_sprintf(cmdName, "Frame CommandBuffer #%u", i);
        vk_SetDebugName(m_vkDevice, VK_OBJECT_TYPE_COMMAND_BUFFER, (uint64_t)m_vkCmdBuffers[i], cmdName);
    }

    m_vkGBufferStaticSecondary.resize(MAX_FRAMES_IN_FLIGHT);
    VkCommandBufferAllocateInfo sai{};
    sai.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    sai.commandPool        = m_vkCmdPool;               // same pool — RESET_COMMAND_BUFFER_BIT already set
    sai.level              = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
    sai.commandBufferCount = MAX_FRAMES_IN_FLIGHT;
    vkAllocateCommandBuffers(m_vkDevice, &sai, m_vkGBufferStaticSecondary.data());
    
    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        string64 n; xr_sprintf(n, "GBuffer Static Secondary #%u", i);
        vk_SetDebugName(m_vkDevice, VK_OBJECT_TYPE_COMMAND_BUFFER, (uint64_t)m_vkGBufferStaticSecondary[i], n);
    }

    // Per-worker command pools and secondary command buffers for MT G-Buffer
    m_vkGBufferWorkerPools.resize(MAX_FRAMES_IN_FLIGHT);
    m_vkGBufferWorkerSecondary.resize(MAX_FRAMES_IN_FLIGHT);
    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i)
    {
        for (uint32_t w = 0; w < VK_GBUFFER_WORKERS; ++w)
        {
            VkCommandPoolCreateInfo cpci{};
            cpci.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
            cpci.queueFamilyIndex = m_vkGraphicsQF;
            cpci.flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
            CHK_VK(vkCreateCommandPool(m_vkDevice, &cpci, nullptr, &m_vkGBufferWorkerPools[i][w]));

            string64 poolName;
            xr_sprintf(poolName, "GBuffer Worker Pool f%u w%u", i, w);
            vk_SetDebugName(m_vkDevice, VK_OBJECT_TYPE_COMMAND_POOL, (uint64_t)m_vkGBufferWorkerPools[i][w], poolName);

            VkCommandBufferAllocateInfo wsai{};
            wsai.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
            wsai.commandPool        = m_vkGBufferWorkerPools[i][w];
            wsai.level              = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
            wsai.commandBufferCount = 1;
            CHK_VK(vkAllocateCommandBuffers(m_vkDevice, &wsai, &m_vkGBufferWorkerSecondary[i][w]));

            string64 cbName;
            xr_sprintf(cbName, "GBuffer Worker CB f%u w%u", i, w);
            vk_SetDebugName(m_vkDevice, VK_OBJECT_TYPE_COMMAND_BUFFER, (uint64_t)m_vkGBufferWorkerSecondary[i][w], cbName);
        }
    }

    m_vkGBufferDynWorkerPools.resize(MAX_FRAMES_IN_FLIGHT);
    m_vkGBufferDynWorkerSecondary.resize(MAX_FRAMES_IN_FLIGHT);
    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i)
    {
        for (uint32_t w = 0; w < VK_GBUFFER_WORKERS; ++w)
        {
            VkCommandPoolCreateInfo cpci{};
            cpci.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
            cpci.queueFamilyIndex = m_vkGraphicsQF;
            cpci.flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
            CHK_VK(vkCreateCommandPool(m_vkDevice, &cpci, nullptr, &m_vkGBufferDynWorkerPools[i][w]));

            string64 poolName;
            xr_sprintf(poolName, "GBuffer Dyn Worker Pool f%u w%u", i, w);
            vk_SetDebugName(m_vkDevice, VK_OBJECT_TYPE_COMMAND_POOL, (uint64_t)m_vkGBufferDynWorkerPools[i][w], poolName);

            VkCommandBufferAllocateInfo wsai{};
            wsai.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
            wsai.commandPool        = m_vkGBufferDynWorkerPools[i][w];
            wsai.level              = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
            wsai.commandBufferCount = 1;
            CHK_VK(vkAllocateCommandBuffers(m_vkDevice, &wsai, &m_vkGBufferDynWorkerSecondary[i][w]));

            string64 cbName;
            xr_sprintf(cbName, "GBuffer Dyn Worker CB f%u w%u", i, w);
            vk_SetDebugName(m_vkDevice, VK_OBJECT_TYPE_COMMAND_BUFFER, (uint64_t)m_vkGBufferDynWorkerSecondary[i][w], cbName);
        }
    }

    m_vkShadowWorkerPools.resize(MAX_FRAMES_IN_FLIGHT);
    m_vkShadowWorkerSecondary.resize(MAX_FRAMES_IN_FLIGHT);
    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i)
    {
        for (uint32_t c = 0; c < VK_SMAP_MAX_CASCADES; ++c)
        {
            for (uint32_t w = 0; w < VK_GBUFFER_WORKERS; ++w)
            {
                VkCommandPoolCreateInfo cpci{};
                cpci.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
                cpci.queueFamilyIndex = m_vkGraphicsQF;
                cpci.flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
                CHK_VK(vkCreateCommandPool(m_vkDevice, &cpci, nullptr, &m_vkShadowWorkerPools[i][c][w]));

                string64 poolName;
                xr_sprintf(poolName, "Shadow Worker Pool f%u c%u w%u", i, c, w);
                vk_SetDebugName(m_vkDevice, VK_OBJECT_TYPE_COMMAND_POOL, (uint64_t)m_vkShadowWorkerPools[i][c][w], poolName);

                VkCommandBufferAllocateInfo wsai{};
                wsai.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
                wsai.commandPool        = m_vkShadowWorkerPools[i][c][w];
                wsai.level              = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
                wsai.commandBufferCount = 1;
                CHK_VK(vkAllocateCommandBuffers(m_vkDevice, &wsai, &m_vkShadowWorkerSecondary[i][c][w]));

                string64 cbName;
                xr_sprintf(cbName, "Shadow Worker CB f%u c%u w%u", i, c, w);
                vk_SetDebugName(m_vkDevice, VK_OBJECT_TYPE_COMMAND_BUFFER, (uint64_t)m_vkShadowWorkerSecondary[i][c][w], cbName);
            }
        }
    }

    m_vkSpotShadowWorkerPools.resize(MAX_FRAMES_IN_FLIGHT);
    m_vkSpotShadowWorkerSecondary.resize(MAX_FRAMES_IN_FLIGHT);
    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i)
    {
        for (uint32_t w = 0; w < VK_GBUFFER_WORKERS; ++w)
        {
            VkCommandPoolCreateInfo cpci{};
            cpci.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
            cpci.queueFamilyIndex = m_vkGraphicsQF;
            cpci.flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
            CHK_VK(vkCreateCommandPool(m_vkDevice, &cpci, nullptr, &m_vkSpotShadowWorkerPools[i][w]));

            string64 poolName;
            xr_sprintf(poolName, "SpotShadow Worker Pool f%u w%u", i, w);
            vk_SetDebugName(m_vkDevice, VK_OBJECT_TYPE_COMMAND_POOL, (uint64_t)m_vkSpotShadowWorkerPools[i][w], poolName);

            VkCommandBufferAllocateInfo wsai{};
            wsai.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
            wsai.commandPool        = m_vkSpotShadowWorkerPools[i][w];
            wsai.level              = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
            wsai.commandBufferCount = 1;
            for (uint32_t b = 0; b < VK_SPOT_SMAP_MAX_BATCHES; ++b)
            {
                CHK_VK(vkAllocateCommandBuffers(m_vkDevice, &wsai, &m_vkSpotShadowWorkerSecondary[i][b][w]));

                string64 cbName;
                xr_sprintf(cbName, "SpotShadow Worker CB f%u b%u w%u", i, b, w);
                vk_SetDebugName(m_vkDevice, VK_OBJECT_TYPE_COMMAND_BUFFER, (uint64_t)m_vkSpotShadowWorkerSecondary[i][b][w], cbName);
            }
        }
    }
}

void CHW::vk_ResetSpotShadowWorkerPools(uint32_t frameSlot)
{
    if (m_vkDevice == VK_NULL_HANDLE || frameSlot >= m_vkSpotShadowWorkerPools.size())
        return;
    for (uint32_t w = 0; w < VK_GBUFFER_WORKERS; ++w)
    {
        if (m_vkSpotShadowWorkerPools[frameSlot][w] != VK_NULL_HANDLE)
            vkResetCommandPool(m_vkDevice, m_vkSpotShadowWorkerPools[frameSlot][w], 0);
    }
}

// ─── Sync objects ─────────────────────────────────────────────────────────────

void CHW::vk_CreateSyncObjects()
{
    VkSemaphoreCreateInfo sci{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VkFenceCreateInfo     fci{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i)
    {
        vkCreateSemaphore(m_vkDevice, &sci, nullptr, &m_vkImageAvailable[i]);
        vkCreateFence(m_vkDevice,     &fci, nullptr, &m_vkInFlightFences[i]);
    }
}

void CHW::vk_DestroySyncObjects()
{
    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i)
    {
        if (m_vkImageAvailable[i] != VK_NULL_HANDLE) { vkDestroySemaphore(m_vkDevice, m_vkImageAvailable[i], nullptr); m_vkImageAvailable[i] = VK_NULL_HANDLE; }
        if (m_vkInFlightFences[i] != VK_NULL_HANDLE) { vkDestroyFence(m_vkDevice,     m_vkInFlightFences[i], nullptr); m_vkInFlightFences[i] = VK_NULL_HANDLE; }
    }
}

// ─── Present ──────────────────────────────────────────────────────────────────

// imageIndex must be the value returned by vkAcquireNextImageKHR immediately before command
// recording for this frame. Swapchain image ordering is driver-defined and never guaranteed
// to match the frame counter, so deriving it from m_vkCurrentFrame % m_vkSCImageCount is wrong.
VkResult CHW::vk_Present(uint32_t imageIndex)
{
    const uint32_t frameSlot = m_vkCurrentFrame % MAX_FRAMES_IN_FLIGHT;

    VkPresentInfoKHR pi{};
    pi.sType              = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores    = &m_vkRenderFinished[imageIndex];
    pi.swapchainCount     = 1;
    pi.pSwapchains        = &m_vkSwapchain;
    pi.pImageIndices      = &imageIndex;

    VkResult res = PresentQueue(&pi);
    m_vkCurrentFrame++;
    return res;
}

// ─── Memory helper ────────────────────────────────────────────────────────────

uint32_t CHW::vk_FindMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags props) const
{
    for (uint32_t i = 0; i < m_vkMemProps.memoryTypeCount; ++i)
        if ((typeFilter & (1u << i)) &&
            (m_vkMemProps.memoryTypes[i].propertyFlags & props) == props)
            return i;
    R_ASSERT2(false, "vk_FindMemoryType — no suitable memory type found");
    return UINT32_MAX;
}

// ─── Validate (debug build only) ─────────────────────────────────────────────

#ifdef DEBUG
// Nothing to validate yet — add VK_EXT_debug_utils messenger here later
#endif

// -----------------------------------------------------------------------------
// Queue Synchronization Wrappers
// -----------------------------------------------------------------------------
VkResult CHW::SubmitQueue(uint32_t submitCount, const VkSubmitInfo* pSubmits, VkFence fence)
{
    std::lock_guard<std::mutex> lock(m_QueueLock);
    return vkQueueSubmit(m_vkGraphicsQueue, submitCount, pSubmits, fence);
}

VkResult CHW::SubmitQueueAndWait(uint32_t submitCount, const VkSubmitInfo* pSubmits)
{
    std::lock_guard<std::mutex> lock(m_QueueLock);
    VkResult res = vkQueueSubmit(m_vkGraphicsQueue, submitCount, pSubmits, VK_NULL_HANDLE);
    if (res == VK_SUCCESS)
        res = vkQueueWaitIdle(m_vkGraphicsQueue);
    return res;
}

VkResult CHW::WaitQueueIdle()
{
    std::lock_guard<std::mutex> lock(m_QueueLock);
    return vkQueueWaitIdle(m_vkGraphicsQueue);
}

// -----------------------------------------------------------------------------
// Deferred Transfers (Fix 1)
// -----------------------------------------------------------------------------
void CHW::QueueTransfer(std::function<void(VkCommandBuffer)> recordCmds, std::function<void()> cleanup)
{
    std::lock_guard<std::mutex> lock(m_TransferMutex);
    m_pendingTransfers.push_back({ recordCmds, cleanup });
}

void CHW::FlushDeferredTransfers()
{
    xr_vector<DeferredTransfer> transfersToProcess;
    {
        std::lock_guard<std::mutex> lock(m_TransferMutex);
        if (m_pendingTransfers.empty()) return;
        transfersToProcess.swap(m_pendingTransfers);
    }

    // [PERF] gate + per-flush timing
    const bool perfLog = !!strstr(Core.Params, "-vk_xfer_perf");
    CTimer     tFlush;              // total flush time
    if (perfLog) tFlush.Start();
    const size_t xferCount = transfersToProcess.size();

    std::lock_guard<std::mutex> poolLock(m_TransferPoolMutex);

    if (m_vkTransferPool == VK_NULL_HANDLE)
    {
        Msg("! CHW::FlushDeferredTransfers - m_vkTransferPool is null!");
        return;
    }

    // Allocate a one-shot command buffer for all transfers
    VkCommandBufferAllocateInfo ai{};
    ai.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool        = m_vkTransferPool;
    ai.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (vkAllocateCommandBuffers(m_vkDevice, &ai, &cmd) != VK_SUCCESS)
    {
        Msg("! CHW::FlushDeferredTransfers - Failed to allocate command buffer");
        return;
    }

    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);

    for (auto& t : transfersToProcess)
    {
        t.recordCmds(cmd);
    }

    vkEndCommandBuffer(cmd);

    // Submit and wait
    VkSubmitInfo si{};
    si.sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers    = &cmd;

    CTimer tWait;                   // just the drain
    if (perfLog) tWait.Start();
    SubmitQueueAndWait(1, &si);

    if (perfLog)
    {
        const float msWait  = tWait.GetElapsed_sec()  * 1000.0f;
        const float msTotal = tFlush.GetElapsed_sec() * 1000.0f;

        static u32   s_frame      = 0xffffffff;
        static u32   s_flushes    = 0;
        static u32   s_xfers      = 0;
        static float s_msWaitSum  = 0.f;
        static float s_msTotalSum = 0.f;

        if (Device.dwFrame != s_frame)
        {
            if (s_frame != 0xffffffff && s_flushes)
                Msg("  VK-XFER  frame %u: flushes=%u xfers=%u waitIdle=%.3fms total=%.3fms",
                    s_frame, s_flushes, s_xfers, s_msWaitSum, s_msTotalSum);
            s_frame = Device.dwFrame; s_flushes = 0; s_xfers = 0;
            s_msWaitSum = 0.f; s_msTotalSum = 0.f;
        }
        s_flushes++; s_xfers += (u32)xferCount;
        s_msWaitSum += msWait; s_msTotalSum += msTotal;
    }

    vkFreeCommandBuffers(m_vkDevice, m_vkTransferPool, 1, &cmd);

    // Cleanup resources (e.g. destroy staging buffers)
    for (auto& t : transfersToProcess)
    {
        t.cleanup();
    }
}

// ─── Light Occlusion Query Pool (VK_QUERY_TYPE_OCCLUSION) ────────────────────

void CHW::vk_CreateOccqPool()
{
    std::lock_guard<std::mutex> lock(m_vkOccqMutex);
    if (m_vkDevice == VK_NULL_HANDLE || m_vkOccqPool != VK_NULL_HANDLE) return;

    VkQueryPoolCreateInfo ci{};
    ci.sType      = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    ci.queryType  = VK_QUERY_TYPE_OCCLUSION;
    ci.queryCount = VK_OCCQ_POOL_SIZE;

    VkResult res = vkCreateQueryPool(m_vkDevice, &ci, nullptr, &m_vkOccqPool);
    if (res != VK_SUCCESS)
    {
        Msg("! VK: vkCreateQueryPool(OCCLUSION, %u) failed (%d) — light occlusion disabled", VK_OCCQ_POOL_SIZE, (int)res);
        m_vkOccqPool = VK_NULL_HANDLE;
        return;
    }

    m_vkOccqPoolInitialized = false;
    m_vkActiveOccqCount     = 0;
    m_vkOccqFreeList.clear();
    m_vkOccqFreeList.reserve(VK_OCCQ_POOL_SIZE);
    for (uint32_t i = 0; i < VK_OCCQ_POOL_SIZE; ++i)
    {
        m_vkOccqState[i]       = VkOccqState::Uninitialized;
        m_vkOccqActive[i]      = false;
        m_vkOccqSubmitFrame[i] = 0;
        m_vkOccqResultRead[i]  = false;
        m_vkOccqFreeList.push_back(VK_OCCQ_POOL_SIZE - 1 - i);
    }
}

void CHW::vk_DestroyOccqPool()
{
    std::lock_guard<std::mutex> lock(m_vkOccqMutex);
    if (m_vkOccqPool != VK_NULL_HANDLE && m_vkDevice != VK_NULL_HANDLE)
    {
        vkDestroyQueryPool(m_vkDevice, m_vkOccqPool, nullptr);
        m_vkOccqPool = VK_NULL_HANDLE;
    }
    m_vkOccqPoolInitialized = false;
    m_vkActiveOccqCount     = 0;
    m_vkOccqFreeList.clear();
}

uint32_t CHW::vk_AllocOccqSlot()
{
    std::lock_guard<std::mutex> lock(m_vkOccqMutex);
    if (m_vkOccqPool == VK_NULL_HANDLE)
        return VK_OCCQ_INVALID;

    if (!m_vkOccqFreeList.empty())
    {
        uint32_t slot = m_vkOccqFreeList.back();
        m_vkOccqFreeList.pop_back();
        m_vkOccqActive[slot]     = false;
        m_vkOccqResultRead[slot] = false;
        return slot;
    }

    // Reclaim a FreedPending slot (e.g. during save/level reload before a frame
    // renders to run vk_ResetPendingOccqQueries). Moving it to NeedsReset preserves
    // m_vkOccqSubmitFrame/ResultRead so GPU reset still waits for in-flight safety,
    // and avoids permanently leaving the new light with vis.Q == nullptr.
    for (uint32_t i = 0; i < VK_OCCQ_POOL_SIZE; ++i)
    {
        if (m_vkOccqState[i] == VkOccqState::FreedPending)
        {
            m_vkOccqState[i]  = VkOccqState::NeedsReset;
            m_vkOccqActive[i] = false;
            return i;
        }
    }

    static bool s_warnedExhausted = false;
    if (!s_warnedExhausted)
    {
        s_warnedExhausted = true;
        Msg("! [VK] Occlusion query pool exhausted (%u slots) — additional lights will fail-open", VK_OCCQ_POOL_SIZE);
    }
    return VK_OCCQ_INVALID;
}

void CHW::vk_FreeOccqSlot(uint32_t slot)
{
    std::lock_guard<std::mutex> lock(m_vkOccqMutex);
    if (slot >= VK_OCCQ_POOL_SIZE || m_vkOccqPool == VK_NULL_HANDLE) return;
    m_vkOccqActive[slot] = false;
    if (m_vkOccqState[slot] == VkOccqState::Reset || m_vkOccqState[slot] == VkOccqState::Uninitialized)
    {
        m_vkOccqFreeList.push_back(slot);
    }
    else
    {
        m_vkOccqState[slot] = VkOccqState::FreedPending;
    }
}

void CHW::vk_ResetPendingOccqQueries(VkCommandBuffer cmd)
{
    std::lock_guard<std::mutex> lock(m_vkOccqMutex);
    if (m_vkOccqPool == VK_NULL_HANDLE || cmd == VK_NULL_HANDLE) return;

    if (!m_vkOccqPoolInitialized)
    {
        vkCmdResetQueryPool(cmd, m_vkOccqPool, 0, VK_OCCQ_POOL_SIZE);
        for (uint32_t i = 0; i < VK_OCCQ_POOL_SIZE; ++i)
        {
            m_vkOccqState[i]      = VkOccqState::Reset;
            m_vkOccqActive[i]     = false;
            m_vkOccqResultRead[i] = false;
        }
        m_vkOccqPoolInitialized = true;
        return;
    }

    const uint32_t curFrame = Device.dwFrame;
    for (uint32_t i = 0; i < VK_OCCQ_POOL_SIZE; ++i)
    {
        if (m_vkOccqState[i] == VkOccqState::NeedsReset)
        {
            if (m_vkOccqResultRead[i] || curFrame >= m_vkOccqSubmitFrame[i] + MAX_FRAMES_IN_FLIGHT)
            {
                vkCmdResetQueryPool(cmd, m_vkOccqPool, i, 1);
                m_vkOccqState[i]      = VkOccqState::Reset;
                m_vkOccqResultRead[i] = false;
            }
        }
        else if (m_vkOccqState[i] == VkOccqState::FreedPending)
        {
            if (m_vkOccqResultRead[i] || curFrame >= m_vkOccqSubmitFrame[i] + MAX_FRAMES_IN_FLIGHT)
            {
                vkCmdResetQueryPool(cmd, m_vkOccqPool, i, 1);
                m_vkOccqState[i]      = VkOccqState::Reset;
                m_vkOccqResultRead[i] = false;
                m_vkOccqFreeList.push_back(i);
            }
        }
    }
}

void CHW::vk_BeginOccq(uint32_t slot)
{
    if (slot >= VK_OCCQ_POOL_SIZE || m_vkOccqPool == VK_NULL_HANDLE || !m_vkOccqPoolInitialized)
        return;
    VkCommandBuffer cmd = RCache.GetActiveCommandBuffer();
    if (cmd == VK_NULL_HANDLE) return;

    if (m_vkOccqState[slot] != VkOccqState::Reset)
    {
        // Light cleared vis.pending (e.g. camera entered volume) without calling vis_update().
        // Mark NeedsReset so it resets before next frame's phase_occq, and fail-open this frame.
        if (m_vkOccqState[slot] == VkOccqState::InFlight)
        {
            m_vkOccqState[slot]      = VkOccqState::NeedsReset;
            m_vkOccqResultRead[slot] = false;
        }
        m_vkOccqActive[slot] = false;
        return;
    }

    vkCmdBeginQuery(cmd, m_vkOccqPool, slot, 0);
    m_vkOccqState[slot]       = VkOccqState::InFlight;
    m_vkOccqActive[slot]      = true;
    m_vkOccqSubmitFrame[slot] = Device.dwFrame;
    m_vkOccqResultRead[slot]  = false;
    ++m_vkActiveOccqCount;
}

void CHW::vk_EndOccq(uint32_t slot)
{
    if (slot >= VK_OCCQ_POOL_SIZE || m_vkOccqPool == VK_NULL_HANDLE) return;
    if (!m_vkOccqActive[slot]) return;
    VkCommandBuffer cmd = RCache.GetActiveCommandBuffer();
    if (cmd != VK_NULL_HANDLE)
        vkCmdEndQuery(cmd, m_vkOccqPool, slot);
    m_vkOccqActive[slot] = false;
    if (m_vkActiveOccqCount > 0) --m_vkActiveOccqCount;
}

HRESULT CHW::vk_GetOccqData(uint32_t slot, void* pData, UINT DataSize, UINT Flags)
{
    auto writeFailOpen = [&]() {
        if (pData && DataSize >= sizeof(uint64_t))
            *reinterpret_cast<uint64_t*>(pData) = 0xFFFFFFFFull;
        else if (pData && DataSize >= sizeof(uint32_t))
            *reinterpret_cast<uint32_t*>(pData) = 0xFFFFFFFFu;
    };

    if (slot >= VK_OCCQ_POOL_SIZE || m_vkOccqPool == VK_NULL_HANDLE || !m_vkOccqPoolInitialized)
    {
        writeFailOpen();
        return S_OK;
    }
    if (m_vkOccqState[slot] != VkOccqState::InFlight)
    {
        writeFailOpen();
        return S_OK;
    }
    if (m_vkOccqSubmitFrame[slot] == Device.dwFrame)
    {
        if (Flags == 0) { writeFailOpen(); return S_OK; }
        return S_FALSE;
    }

    uint64_t result = 0;
    VkResult vr = vkGetQueryPoolResults(
        m_vkDevice, m_vkOccqPool, slot, 1,
        sizeof(uint64_t), &result, sizeof(uint64_t),
        VK_QUERY_RESULT_64_BIT);

    if (vr == VK_NOT_READY)
    {
        if (Flags == 0) { writeFailOpen(); return S_OK; }
        return S_FALSE;
    }
    if (vr != VK_SUCCESS)
    {
        m_vkOccqState[slot]      = VkOccqState::NeedsReset;
        m_vkOccqResultRead[slot] = false;
        writeFailOpen();
        return E_FAIL;
    }

    if (pData && DataSize >= sizeof(uint64_t))
        *reinterpret_cast<uint64_t*>(pData) = result;
    else if (pData && DataSize >= sizeof(uint32_t))
        *reinterpret_cast<uint32_t*>(pData) = static_cast<uint32_t>(result);

    m_vkOccqState[slot]      = VkOccqState::NeedsReset;
    m_vkOccqResultRead[slot] = true;
    return S_OK;
}

CHW HW;
