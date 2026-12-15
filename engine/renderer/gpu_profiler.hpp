#pragma once

#include "utils/profiler.hpp"

#include <array>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace looper::renderer {

class GpuProfiler
{
 public:
   static constexpr uint32_t MAX_QUERIES_PER_FRAME = 64U;
   static constexpr uint32_t MAX_PASSES_PER_FRAME = MAX_QUERIES_PER_FRAME / 2U;
   static constexpr uint32_t FRAME_SLOTS = 2U;

   void
   Create(VkPhysicalDevice physicalDevice, VkDevice device, uint32_t graphicsQueueFamily);

   void
   Destroy();

   [[nodiscard]] bool
   IsSupported() const;

   void
   ResolveFrame(uint32_t frameIndex);

   void
   BeginFrame(VkCommandBuffer commandBuffer, uint32_t frameIndex);

   int32_t
   BeginPass(VkCommandBuffer commandBuffer, uint32_t frameIndex, const char* name);

   void
   EndPass(VkCommandBuffer commandBuffer, uint32_t frameIndex, int32_t passIndex);

   class ScopedPass
   {
    public:
      ScopedPass(GpuProfiler* profiler, VkCommandBuffer commandBuffer, uint32_t frameIndex,
                 const char* name);
      ~ScopedPass();

      ScopedPass(const ScopedPass&) = delete;
      ScopedPass&
      operator=(const ScopedPass&) = delete;
      ScopedPass(ScopedPass&&) = delete;
      ScopedPass&
      operator=(ScopedPass&&) = delete;

    private:
      GpuProfiler* profiler_ = nullptr;
      VkCommandBuffer commandBuffer_ = VK_NULL_HANDLE;
      uint32_t frameIndex_ = 0;
      int32_t passIndex_ = -1;
   };

 private:
   struct PassRecord
   {
      const char* name = nullptr;
      uint32_t startQuery = 0;
      uint32_t endQuery = 0;
      uint16_t depth = 0;
      bool completed = false;
   };

   struct FramePool
   {
      VkQueryPool queryPool = VK_NULL_HANDLE;
      std::array< PassRecord, MAX_PASSES_PER_FRAME > passes;
      uint32_t passCount = 0;
      uint32_t activeQueries = 0;
      uint16_t depth = 0;
      bool hasPendingResults = false;
   };

   VkDevice device_ = VK_NULL_HANDLE;
   float timestampPeriodNs_ = 0.0f;
   bool supported_ = false;
   std::array< FramePool, FRAME_SLOTS > frames_;
};

} // namespace looper::renderer
