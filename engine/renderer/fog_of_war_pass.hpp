#pragma once

#include "buffer.hpp"
#include "fog_of_war.hpp"

#include <array>
#include <cstdint>
#include <vk_mem_alloc.h>
#include <vulkan/vulkan.h>

namespace looper::renderer {

struct RenderData;
class GpuProfiler;

// Dedicated 1x viewport-resolution 360-degree Line-of-Sight Fog of War pass with
// persistent world-space exploration memory. Runs independently of Radiance Cascades
// so lit and unlit levels both receive sharp, full-viewport wall shadows.
class FogOfWarPass
{
 public:
   void
   Create(const RenderData& renderData);
   void
   Destroy();
   void
   ResetExplored();
   void
   Record(VkCommandBuffer commandBuffer, const RenderData& renderData, uint32_t frameIndex,
          GpuProfiler* gpuProfiler = nullptr);

   [[nodiscard]] VkDescriptorImageInfo
   GetVisibility(uint32_t frame) const;
   [[nodiscard]] VkDescriptorImageInfo
   GetExplored() const;
   [[nodiscard]] VkImage
   GetVisibilityImage(uint32_t frame) const;
   [[nodiscard]] VkImage
   GetExploredImage() const;
   [[nodiscard]] uint32_t
   GetWidth() const
   {
      return width_;
   }
   [[nodiscard]] uint32_t
   GetHeight() const
   {
      return height_;
   }
   [[nodiscard]] static constexpr uint32_t
   GetExploredExtent()
   {
      return EXPLORED_EXTENT;
   }

 private:
   static constexpr uint32_t POLAR_RAYS = 4096U;
   static constexpr uint32_t EXPLORED_EXTENT = 2048U;
   static constexpr uint32_t MAX_VIEWPORT_RESOLUTION = 1280U;

   struct Image
   {
      VkImage image = VK_NULL_HANDLE;
      VkImageView view = VK_NULL_HANDLE;
      VmaAllocation allocation = VK_NULL_HANDLE;
   };

   struct Frame
   {
      Image occluder;
      Image visibility;
      Buffer polarDepth = {};
      VkDescriptorSet polarSet = VK_NULL_HANDLE;
      VkDescriptorSet visSet = VK_NULL_HANDLE;
      VkDescriptorSet exploreSet = VK_NULL_HANDLE;
   };

   static Image
   CreateImage(uint32_t width, uint32_t height, VkFormat format, VkImageUsageFlags usage);
   static void
   DestroyImage(Image& image);
   void
   CreateOccluderPipeline(const RenderData& renderData);
   [[nodiscard]] VkPipeline
   CreateComputePipeline(const char* shader, VkPipelineLayout layout,
                         VkPipelineCache pipelineCache) const;

   std::array< Frame, 2 > frames_ = {};
   Image exploredMap_;
   uint32_t width_ = 1U;
   uint32_t height_ = 1U;
   bool pendingResetExplored_ = false;
   VkSampler nearestSampler_ = VK_NULL_HANDLE;
   VkSampler linearSampler_ = VK_NULL_HANDLE;
   VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
   VkPipelineLayout occluderLayout_ = VK_NULL_HANDLE;
   VkPipeline occluderPipeline_ = VK_NULL_HANDLE;
   VkDescriptorSetLayout polarSetLayout_ = VK_NULL_HANDLE;
   VkPipelineLayout polarLayout_ = VK_NULL_HANDLE;
   VkPipeline polarPipeline_ = VK_NULL_HANDLE;
   VkDescriptorSetLayout visSetLayout_ = VK_NULL_HANDLE;
   VkPipelineLayout visLayout_ = VK_NULL_HANDLE;
   VkPipeline visPipeline_ = VK_NULL_HANDLE;
   VkDescriptorSetLayout exploreSetLayout_ = VK_NULL_HANDLE;
   VkPipelineLayout exploreLayout_ = VK_NULL_HANDLE;
   VkPipeline explorePipeline_ = VK_NULL_HANDLE;
};

} // namespace looper::renderer
