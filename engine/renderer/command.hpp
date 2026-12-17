#pragma once

#include <span>
#include <vulkan/vulkan.h>

namespace looper::renderer {

class Command
{
 public:
   static VkCommandBuffer
   BeginSingleTimeCommands();

   static void
   EndSingleTimeCommands(VkCommandBuffer commandBuffer);

   [[nodiscard]] static VkImageMemoryBarrier2
   MakeImageBarrier(VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                    VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                    VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess,
                    VkImageAspectFlags aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                    uint32_t baseMipLevel = 0, uint32_t levelCount = 1);

   static void
   PipelineBarrier(VkCommandBuffer commandBuffer,
                   std::span< const VkImageMemoryBarrier2 > imageBarriers);

   static void
   TransitionImage(VkCommandBuffer commandBuffer, VkImage image, VkImageLayout oldLayout,
                   VkImageLayout newLayout, VkPipelineStageFlags2 srcStage,
                   VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage,
                   VkAccessFlags2 dstAccess,
                   VkImageAspectFlags aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                   uint32_t baseMipLevel = 0, uint32_t levelCount = 1);
};

} // namespace looper::renderer
