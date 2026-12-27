#include "gpu_profiler.hpp"

#include <cmath>
#include <vector>

namespace looper::renderer {

void
GpuProfiler::Create(VkPhysicalDevice physicalDevice, VkDevice device, uint32_t graphicsQueueFamily)
{
   Destroy();

   device_ = device;
   supported_ = false;
   timestampPeriodNs_ = 0.0f;

   if (physicalDevice == VK_NULL_HANDLE || device == VK_NULL_HANDLE)
   {
      return;
   }

   VkPhysicalDeviceProperties props = {};
   vkGetPhysicalDeviceProperties(physicalDevice, &props);
   timestampPeriodNs_ = props.limits.timestampPeriod;

   uint32_t queueFamilyCount = 0;
   vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &queueFamilyCount, nullptr);
   std::vector< VkQueueFamilyProperties > queueFamilies(queueFamilyCount);
   vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &queueFamilyCount, queueFamilies.data());

   if (timestampPeriodNs_ <= 0.0f || graphicsQueueFamily >= queueFamilyCount
       || queueFamilies.at(graphicsQueueFamily).timestampValidBits == 0U)
   {
      return;
   }

   VkQueryPoolCreateInfo poolInfo = {};
   poolInfo.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
   poolInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
   poolInfo.queryCount = MAX_QUERIES_PER_FRAME;

   for (auto& frame : frames_)
   {
      if (vkCreateQueryPool(device_, &poolInfo, nullptr, &frame.queryPool) != VK_SUCCESS)
      {
         Destroy();
         return;
      }
      frame.passCount = 0;
      frame.activeQueries = 0;
      frame.depth = 0;
      frame.hasPendingResults = false;
   }

   supported_ = true;
}

void
GpuProfiler::Destroy()
{
   if (device_ != VK_NULL_HANDLE)
   {
      for (auto& frame : frames_)
      {
         if (frame.queryPool != VK_NULL_HANDLE)
         {
            vkDestroyQueryPool(device_, frame.queryPool, nullptr);
            frame.queryPool = VK_NULL_HANDLE;
         }
         frame.passCount = 0;
         frame.activeQueries = 0;
         frame.depth = 0;
         frame.hasPendingResults = false;
      }
   }

   supported_ = false;
   device_ = VK_NULL_HANDLE;
}

bool
GpuProfiler::IsSupported() const
{
   return supported_;
}

void
GpuProfiler::ResolveFrame(uint32_t frameIndex)
{
   if (!supported_ || frameIndex >= FRAME_SLOTS)
   {
      return;
   }

   auto& frame = frames_.at(frameIndex);
   if (!frame.hasPendingResults || frame.activeQueries == 0U)
   {
      frame.hasPendingResults = false;
      return;
   }

   std::array< uint64_t, MAX_QUERIES_PER_FRAME > rawTimestamps = {};
   const VkResult res = vkGetQueryPoolResults(
      device_, frame.queryPool, 0, frame.activeQueries,
      static_cast< size_t >(frame.activeQueries) * sizeof(uint64_t), rawTimestamps.data(),
      sizeof(uint64_t), VK_QUERY_RESULT_64_BIT);

   frame.hasPendingResults = false;
   if (res != VK_SUCCESS)
   {
      return;
   }

   std::vector< GpuProfileEvent > resolved;
   resolved.reserve(frame.passCount);
   const auto period = static_cast< double >(timestampPeriodNs_);

   for (uint32_t i = 0; i < frame.passCount; ++i)
   {
      const auto& pass = frame.passes.at(i);
      if (!pass.completed || pass.startQuery >= frame.activeQueries
          || pass.endQuery >= frame.activeQueries)
      {
         continue;
      }

      const uint64_t startTicks = rawTimestamps.at(pass.startQuery);
      const uint64_t endTicks = rawTimestamps.at(pass.endQuery);
      if (startTicks == 0U || endTicks == 0U)
      {
         continue;
      }
      const uint64_t deltaTicks = endTicks >= startTicks ? (endTicks - startTicks) : 0U;

      resolved.push_back({
         .name = pass.name,
         .startNs = static_cast< uint64_t >(std::llround(static_cast< double >(startTicks) * period)),
         .durationNs =
            static_cast< uint64_t >(std::llround(static_cast< double >(deltaTicks) * period)),
         .depth = pass.depth,
      });
   }

   Profiler::SubmitGpuEvents(std::move(resolved));
}

void
GpuProfiler::BeginFrame(VkCommandBuffer commandBuffer, uint32_t frameIndex)
{
   if (!supported_ || frameIndex >= FRAME_SLOTS || !Profiler::IsEnabled())
   {
      return;
   }

   auto& frame = frames_.at(frameIndex);
   frame.passCount = 0;
   frame.activeQueries = 0;
   frame.depth = 0;
   frame.hasPendingResults = true;

   vkCmdResetQueryPool(commandBuffer, frame.queryPool, 0, MAX_QUERIES_PER_FRAME);
}

int32_t
GpuProfiler::BeginPass(VkCommandBuffer commandBuffer, uint32_t frameIndex, const char* name)
{
   if (!supported_ || frameIndex >= FRAME_SLOTS || !Profiler::IsEnabled() || name == nullptr)
   {
      return -1;
   }

   auto& frame = frames_.at(frameIndex);
   if (!frame.hasPendingResults || frame.passCount >= MAX_PASSES_PER_FRAME
       || (frame.activeQueries + 2U) > MAX_QUERIES_PER_FRAME)
   {
      return -1;
   }

   const uint32_t passIdx = frame.passCount++;
   const uint32_t startQuery = frame.activeQueries++;
   auto& record = frame.passes.at(passIdx);
   record = {
      .name = name,
      .startQuery = startQuery,
      .endQuery = 0,
      .depth = frame.depth++,
      .completed = false,
   };

   vkCmdWriteTimestamp2(commandBuffer, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, frame.queryPool,
                        startQuery);
   return static_cast< int32_t >(passIdx);
}

void
GpuProfiler::EndPass(VkCommandBuffer commandBuffer, uint32_t frameIndex, int32_t passIndex)
{
   if (!supported_ || frameIndex >= FRAME_SLOTS || passIndex < 0)
   {
      return;
   }

   auto& frame = frames_.at(frameIndex);
   const auto idx = static_cast< uint32_t >(passIndex);
   if (idx >= frame.passCount || frame.activeQueries >= MAX_QUERIES_PER_FRAME)
   {
      return;
   }

   const uint32_t endQuery = frame.activeQueries++;
   auto& record = frame.passes.at(idx);
   record.endQuery = endQuery;
   record.completed = true;
   if (frame.depth > 0U)
   {
      --frame.depth;
   }

   vkCmdWriteTimestamp2(commandBuffer, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, frame.queryPool,
                        endQuery);
}

GpuProfiler::ScopedPass::ScopedPass(GpuProfiler* profiler, VkCommandBuffer commandBuffer,
                                    uint32_t frameIndex, const char* name)
   : profiler_(profiler), commandBuffer_(commandBuffer), frameIndex_(frameIndex)
{
   if (profiler_ != nullptr && commandBuffer_ != VK_NULL_HANDLE)
   {
      passIndex_ = profiler_->BeginPass(commandBuffer_, frameIndex_, name);
   }
}

GpuProfiler::ScopedPass::~ScopedPass()
{
   if (profiler_ != nullptr && passIndex_ >= 0)
   {
      profiler_->EndPass(commandBuffer_, frameIndex_, passIndex_);
   }
}

} // namespace looper::renderer
