#pragma once

#include <vector>
#include <vk_mem_alloc.h>
#include <vulkan/vulkan.h>

namespace looper::renderer {

class Buffer
{
 public:
   static Buffer
   CreateBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties);

   static void
   CopyBuffer(VkBuffer srcBuffer, VkBuffer dstBuffer, VkDeviceSize size);

   void
   Map();

   void
   Unmap();

   void
   CopyData(const void* data) const;

   void
   CopyDataWithStaging(const void* data, const size_t dataSize) const;

   static void
   CopyDataToImageWithStaging(VkImage image, const void* data, const size_t dataSize,
                              const std::vector< VkBufferImageCopy >& copyRegions);

   void
   Flush(VkDeviceSize size = VK_WHOLE_SIZE, VkDeviceSize offset = 0) const;

   void
   SetupDescriptor(VkDeviceSize size = VK_WHOLE_SIZE, VkDeviceSize offset = 0);

   void
   Destroy();

 public:
   void* mappedMemory_ = nullptr;
   bool mapped_ = false;
   bool persistentlyMapped_ = false;
   VkBuffer buffer_ = VK_NULL_HANDLE;
   VkDeviceSize bufferSize_ = 0;
   VmaAllocation allocation_ = VK_NULL_HANDLE;
   VkDescriptorBufferInfo descriptor_ = {};
};


} // namespace looper::renderer
