#include "command.hpp"
#include "vulkan_common.hpp"

#include <array>

namespace looper::renderer {

VkCommandBuffer
Command::BeginSingleTimeCommands()
{
   VkCommandBufferAllocateInfo allocInfo = {};
   allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   allocInfo.commandPool = Data::commandPool;
   allocInfo.commandBufferCount = 1;

   VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
   vk_check_error(vkAllocateCommandBuffers(Data::vk_device, &allocInfo, &commandBuffer),
                  "Failed to allocate single-time command buffer!");

   VkCommandBufferBeginInfo beginInfo = {};
   beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

   vk_check_error(vkBeginCommandBuffer(commandBuffer, &beginInfo),
                  "Failed to begin single-time command buffer!");

   return commandBuffer;
}

void
Command::EndSingleTimeCommands(VkCommandBuffer commandBuffer)
{
   vk_check_error(vkEndCommandBuffer(commandBuffer), "Failed to end single-time command buffer!");

   VkFenceCreateInfo fenceInfo = {};
   fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
   VkFence submitFence = VK_NULL_HANDLE;
   vk_check_error(vkCreateFence(Data::vk_device, &fenceInfo, nullptr, &submitFence),
                  "Failed to create single-time command fence!");

   VkCommandBufferSubmitInfo cmdInfo = {};
   cmdInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
   cmdInfo.commandBuffer = commandBuffer;

   VkSubmitInfo2 submitInfo = {};
   submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
   submitInfo.commandBufferInfoCount = 1;
   submitInfo.pCommandBufferInfos = &cmdInfo;

   vk_check_error(vkQueueSubmit2(Data::vk_graphicsQueue, 1, &submitInfo, submitFence),
                  "Failed to submit single-time command buffer!");
   vk_check_error(vkWaitForFences(Data::vk_device, 1, &submitFence, VK_TRUE, UINT64_MAX),
                  "Failed waiting for single-time command fence!");

   vkDestroyFence(Data::vk_device, submitFence, nullptr);
   vkFreeCommandBuffers(Data::vk_device, Data::commandPool, 1, &commandBuffer);
}

VkImageMemoryBarrier2
Command::MakeImageBarrier(VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                          VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                          VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess,
                          VkImageAspectFlags aspectMask, uint32_t baseMipLevel, uint32_t levelCount)
{
   VkImageMemoryBarrier2 barrier = {};
   barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
   barrier.srcStageMask = srcStage;
   barrier.srcAccessMask = srcAccess;
   barrier.dstStageMask = dstStage;
   barrier.dstAccessMask = dstAccess;
   barrier.oldLayout = oldLayout;
   barrier.newLayout = newLayout;
   barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   barrier.image = image;
   barrier.subresourceRange = {
      .aspectMask = aspectMask,
      .baseMipLevel = baseMipLevel,
      .levelCount = levelCount,
      .baseArrayLayer = 0,
      .layerCount = 1,
   };
   return barrier;
}

void
Command::PipelineBarrier(VkCommandBuffer commandBuffer,
                         std::span< const VkImageMemoryBarrier2 > imageBarriers)
{
   if (imageBarriers.empty())
   {
      return;
   }

   VkDependencyInfo dependencyInfo = {};
   dependencyInfo.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
   dependencyInfo.imageMemoryBarrierCount = static_cast< uint32_t >(imageBarriers.size());
   dependencyInfo.pImageMemoryBarriers = imageBarriers.data();
   vkCmdPipelineBarrier2(commandBuffer, &dependencyInfo);
}

void
Command::TransitionImage(VkCommandBuffer commandBuffer, VkImage image, VkImageLayout oldLayout,
                         VkImageLayout newLayout, VkPipelineStageFlags2 srcStage,
                         VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage,
                         VkAccessFlags2 dstAccess, VkImageAspectFlags aspectMask,
                         uint32_t baseMipLevel, uint32_t levelCount)
{
   const std::array< VkImageMemoryBarrier2, 1 > barriers = {
      MakeImageBarrier(image, oldLayout, newLayout, srcStage, srcAccess, dstStage, dstAccess,
                       aspectMask, baseMipLevel, levelCount),
   };
   PipelineBarrier(commandBuffer, barriers);
}

} // namespace looper::renderer
