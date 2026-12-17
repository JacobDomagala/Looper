#include "buffer.hpp"
#include "command.hpp"
#include "utils/assert.hpp"
#include "vulkan_common.hpp"

#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>

#include <cstring>

namespace looper::renderer {

void
Buffer::Map()
{
   if (allocation_ != VK_NULL_HANDLE && !mapped_)
   {
      vk_check_error(vmaMapMemory(Data::vk_hAllocator, allocation_, &mappedMemory_),
                     "Buffer::Map failed!");
      mapped_ = true;
   }
}

void
Buffer::Unmap()
{
   if (allocation_ != VK_NULL_HANDLE && mapped_ && !persistentlyMapped_)
   {
      vmaUnmapMemory(Data::vk_hAllocator, allocation_);
      mapped_ = false;
      mappedMemory_ = nullptr;
   }
}

void
Buffer::CopyData(const void* data) const
{
   utils::Assert(mapped_ && mappedMemory_ != nullptr, "Buffer is not mapped!");
   if (!mapped_ || mappedMemory_ == nullptr)
   {
      return;
   }
   memcpy(mappedMemory_, data, bufferSize_);
}

void
Buffer::CopyDataWithStaging(const void* data, const size_t dataSize) const
{
   auto stagingBuffer = Buffer::CreateBuffer(dataSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                                | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

   memcpy(stagingBuffer.mappedMemory_, data, dataSize);

   Buffer::CopyBuffer(stagingBuffer.buffer_, buffer_, dataSize);
   stagingBuffer.Destroy();
}

void
Buffer::CopyDataToImageWithStaging(VkImage image, const void* data, const size_t dataSize,
                                   const std::vector< VkBufferImageCopy >& copyRegions)
{
   auto stagingBuffer = Buffer::CreateBuffer(dataSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                                | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

   memcpy(stagingBuffer.mappedMemory_, data, dataSize);

   auto* commandBuffer = Command::BeginSingleTimeCommands();

   vkCmdCopyBufferToImage(commandBuffer, stagingBuffer.buffer_, image,
                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                          static_cast< uint32_t >(copyRegions.size()), copyRegions.data());

   Command::EndSingleTimeCommands(commandBuffer);

   stagingBuffer.Destroy();
}

void
Buffer::SetupDescriptor([[maybe_unused]] VkDeviceSize size, VkDeviceSize offset)
{
   descriptor_.offset = offset;
   descriptor_.buffer = buffer_;
   descriptor_.range = bufferSize_;
}

Buffer
Buffer::CreateBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties)
{
   Buffer newBuffer = {};
   newBuffer.bufferSize_ = size;

   VkBufferCreateInfo bufferInfo = {};
   bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   bufferInfo.size = size;
   bufferInfo.usage = usage;
   bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

   VmaAllocationCreateInfo allocInfo = {};
   allocInfo.usage = VMA_MEMORY_USAGE_AUTO;

   if ((properties & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0U)
   {
      allocInfo.flags =
         VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
   }

   allocInfo.requiredFlags = properties;

   VmaAllocationInfo allocationInfo = {};
   vk_check_error(vmaCreateBuffer(Data::vk_hAllocator, &bufferInfo, &allocInfo, &newBuffer.buffer_,
                                  &newBuffer.allocation_, &allocationInfo),
                  "Buffer::CreateBuffer failed!");

   if (allocationInfo.pMappedData != nullptr)
   {
      newBuffer.mappedMemory_ = allocationInfo.pMappedData;
      newBuffer.mapped_ = true;
      newBuffer.persistentlyMapped_ = true;
   }

   newBuffer.SetupDescriptor();

   return newBuffer;
}

void
Buffer::CopyBuffer(VkBuffer srcBuffer, VkBuffer dstBuffer, VkDeviceSize size)
{
   auto* commandBuffer = Command::BeginSingleTimeCommands();

   VkBufferCopy copyRegion = {};
   copyRegion.size = size;
   vkCmdCopyBuffer(commandBuffer, srcBuffer, dstBuffer, 1, &copyRegion);

   Command::EndSingleTimeCommands(commandBuffer);
}

void
Buffer::Flush(VkDeviceSize size, VkDeviceSize offset) const
{
   if (allocation_ == VK_NULL_HANDLE)
   {
      return;
   }

   vk_check_error(vmaFlushAllocation(Data::vk_hAllocator, allocation_, offset, size),
                  "Buffer::Flush error!");
}

void
Buffer::Destroy()
{
   if (allocation_ == VK_NULL_HANDLE && buffer_ == VK_NULL_HANDLE)
   {
      return;
   }

   Unmap();

   vmaDestroyBuffer(Data::vk_hAllocator, buffer_, allocation_);
   buffer_ = VK_NULL_HANDLE;
   allocation_ = VK_NULL_HANDLE;
   mappedMemory_ = nullptr;
   mapped_ = false;
   persistentlyMapped_ = false;
   bufferSize_ = 0;
}

} // namespace looper::renderer
