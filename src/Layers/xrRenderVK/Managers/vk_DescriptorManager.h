// Descriptor Set Pooling and allocation
#pragma once
#include "stdafx.h"
#include <vulkan/vulkan.h>
#include <unordered_map>
#include <mutex>
#include <atomic>
#include "vk_MemoryManager.h"   // FIX 2.1: use VMA for ring buffer allocation

// Bumped whenever any live VkImageView/VkSampler that could be embedded in a
// persistent descriptor set is destroyed (texture unload, RT resize, swapchain
// resize). vk_DescriptorManager compares this once per frame in BeginFrame()
// and fully flushes its persistent cache/pools if it changed since last seen.
// Deliberately NOT included in vk_DescriptorManager.h's includes chain requirement —
// declared here as a free extern so vk_Texture.cpp / vk_SH_RT.cpp / vk_HW.cpp can
// bump it without pulling in the whole descriptor manager.
extern std::atomic<uint64_t> g_vkDescriptorEpoch;

// Maintain a ring buffer of pools matched to the frames in flight
constexpr uint32_t VK_MAX_FRAMES_IN_FLIGHT = CHW::MAX_FRAMES_IN_FLIGHT;

// VS StructuredBuffer binding. Shaders declare it with [[vk::binding(96)]]; it sits above every
// UBO/texture/sampler binding so dynamic offsets stay in binding order (UBOs first, then storage).
constexpr uint32_t VK_VS_STORAGE_BINDING = 96;
// Fixed descriptor range of a dynamic storage binding = max bytes a single draw may read
// (8192 detail instances x 48 bytes, matching the DX11 largest instance buffer).
constexpr uint32_t VK_INSTANCE_RING_DRAW_RANGE = 8192 * 48;

class vk_DescriptorManager
{
    static constexpr uint32_t kMaxConcurrentContexts = 16;

    // Context 0 must independently survive a FULL serial frame — either
    // -vk_mt_record_off is used, or any single frame's scene-size fallback
    // (totalPackets < kMinPacketsPerWorker*2 in rVK.cpp) dips below the MT
    // threshold, both of which funnel 100% of static-geometry recording
    // through context 0 alone. 64MB matches the proven pre-MT single-context
    // budget (m_maxBufferSize before this split existed).
    static constexpr size_t kPrimaryReserveBytes   = 64ull * 1024 * 1024;
    // Proven sufficient per-worker MT share — validated via -vk_mt_diag with
    // no "slice exhausted" warnings across Steps 1-3 testing (4MB/worker at
    // up to ~3300 uniform calls/frame).
    static constexpr size_t kPerWorkerReserveBytes = 4ull  * 1024 * 1024;

    VkDevice m_device;

    // A separate pool for each frame in flight, per context
    VkDescriptorPool m_descriptorPools[VK_MAX_FRAMES_IN_FLIGHT][kMaxConcurrentContexts];
    uint32_t m_currentFrameIndex;

    // FIX 2.1: Dynamic Uniform Buffer — now managed through VMA instead of raw vkAllocateMemory
    VkBuffer     m_dynamicUniformBuffer[VK_MAX_FRAMES_IN_FLIGHT];
    VmaAllocation m_dynamicUniformAlloc[VK_MAX_FRAMES_IN_FLIGHT];  // was VkDeviceMemory
    void*        m_dynamicUniformMapped[VK_MAX_FRAMES_IN_FLIGHT];

    size_t m_dynamicAlignment;
    size_t m_maxBufferSize;

    // Per-frame host-visible storage ring for instanced draws (detail grass). Main-thread only.
    static constexpr size_t kInstanceRingBytes = 16ull * 1024 * 1024;
    VkBuffer      m_instanceBuffer[VK_MAX_FRAMES_IN_FLIGHT];
    VmaAllocation m_instanceAlloc[VK_MAX_FRAMES_IN_FLIGHT];
    void*         m_instanceMapped[VK_MAX_FRAMES_IN_FLIGHT];
    size_t        m_instanceAlignment = 256;
    size_t        m_instanceOffset    = 0;

    // FIX 5.x: one exclusive ring-slice per g_vkWorkerId value, so AllocateDynamicUniform
    // never needs m_mutex. Must be >= dx10ConstantBuffer::VK_CB_MAX_WORKERS (16) so every
    // valid g_vkWorkerId maps to a slice.
    size_t m_sliceBase[kMaxConcurrentContexts];
    size_t m_sliceCapacity[kMaxConcurrentContexts];
    size_t m_sliceOffset[kMaxConcurrentContexts];

    bool     m_contextLayoutReady  = false;
    bool     m_mtRecordConfigured  = false;
    uint32_t m_activeWorkerCap     = 0;   // 0 == MT unavailable/disabled this session

    static constexpr uint32_t kCacheShards = 16;
    mutable std::mutex m_cacheMutex[kCacheShards];
    std::unordered_map<uint64_t, VkDescriptorSet> m_setCache[VK_MAX_FRAMES_IN_FLIGHT][kCacheShards];

    // ── Increment 8.3: cross-frame persistent descriptor set cache ──────────
    // Unlike m_descriptorPools[frame][ctx] (reset every BeginFrame), these pools
    // and this cache survive across frames. Only flushed when g_vkDescriptorEpoch
    // changes (a real texture/RT view was destroyed somewhere).
    static constexpr uint32_t kPersistentMaxSetsPerContext = 4096;
    VkDescriptorPool m_persistentPool = VK_NULL_HANDLE;
    std::mutex m_persistentAllocMutex;
    mutable std::mutex m_persistentCacheMutex[kCacheShards];
    std::unordered_map<uint64_t, VkDescriptorSet> m_persistentSetCache[kCacheShards];
    uint64_t m_lastSeenDescriptorEpoch = 0;
    bool     m_persistentPoolExhaustedWarned = false;

    void CreatePersistentPools();
    void FlushPersistentCacheIfEpochChanged();   // main-thread only, called from BeginFrame

public:
    vk_DescriptorManager();
    ~vk_DescriptorManager();

    void Initialize(VkDevice device, VkPhysicalDevice physDevice);
    void Destroy();

    // Called at the start of each frame to rotate the ring buffer
    void BeginFrame(uint32_t frameIndex);

    // Allocates a fresh descriptor set from the current frame's pool
    VkDescriptorSet AllocateDescriptorSet(VkDescriptorSetLayout layout);

    // Allocates a chunk of memory from the current frame's Dynamic Uniform Buffer
    // Returns the byte offset within the buffer and a pointer to write data into
    void* AllocateDynamicUniform(size_t size, uint32_t& outOffset);

    // Returns the current dynamic uniform buffer
    VkBuffer GetCurrentDynamicBuffer() const { return m_dynamicUniformBuffer[m_currentFrameIndex]; }

    // Allocates `size` bytes (<= VK_INSTANCE_RING_DRAW_RANGE) from this frame's instance storage ring.
    // Returns a mapped write pointer and the dynamic offset, or nullptr when the ring is exhausted.
    void* AllocateInstanceData(size_t size, uint32_t& outOffset);
    VkBuffer GetCurrentInstanceBuffer() const { return m_instanceBuffer[m_currentFrameIndex]; }

    // Diagnostics: bytes consumed this frame / total capacity of a context's uniform slice.
    size_t GetSliceUsed(uint32_t slot) const     { return slot < kMaxConcurrentContexts ? m_sliceOffset[slot]   : 0; }
    size_t GetSliceCapacity(uint32_t slot) const { return slot < kMaxConcurrentContexts ? m_sliceCapacity[slot] : 0; }

    VkDescriptorSet FindCachedSet(uint64_t hash) const;
    void InsertCachedSet(uint64_t hash, VkDescriptorSet set);

    // Returns VK_NULL_HANDLE on miss. Safe to call from any worker (shard-locked).
    VkDescriptorSet FindPersistentSet(uint64_t hash) const;
    void InsertPersistentSet(uint64_t hash, VkDescriptorSet set);
    // Allocates from context 0's persistent pool ONLY — persistent sets are built
    // once and read by all workers afterward, so there is no need for a persistent
    // pool per worker context; this also avoids fragmenting the 4096-set budget
    // across up to 16 contexts. Thread-safe via m_persistentCacheMutex sharding
    // is NOT sufficient here (vkAllocateDescriptorSets on a shared pool isn't
    // reentrant) — guard allocation itself with a dedicated small mutex.
    VkDescriptorSet AllocatePersistentDescriptorSet(VkDescriptorSetLayout layout);

private:
    void EnsureContextLayout();   // one-time: detect config, compute slice base/capacity
    void CreateDescriptorPools();
    void CreateDynamicUniformBuffers(VkPhysicalDevice physDevice);
    void CreateInstanceBuffers(VkPhysicalDevice physDevice);
};

extern vk_DescriptorManager DescriptorManager;
