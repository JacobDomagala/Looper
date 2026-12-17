#include "texture.hpp"
#include "buffer.hpp"
#include "command.hpp"
#include "core/thread_pool.hpp"
#include "logger/logger.hpp"
#include "renderer.hpp"
#include "time/scoped_timer.hpp"
#include "utils/assert.hpp"
#include "utils/file_manager.hpp"
#include "utils/profiler.hpp"
#include "vulkan_common.hpp"

#include <algorithm>
#include <cstring>
#include <future>
#include <iterator>
#include <ranges>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <utility>

namespace looper::renderer {

/**************************************************************************************************
 ****************************************** TEXTURE ***********************************************
 *************************************************************************************************/

void
Texture::Destroy()
{
   if (m_textureSampler != VK_NULL_HANDLE)
   {
      vkDestroySampler(Data::vk_device, m_textureSampler, nullptr);
      m_textureSampler = VK_NULL_HANDLE;
   }
   if (m_textureImageView != VK_NULL_HANDLE)
   {
      vkDestroyImageView(Data::vk_device, m_textureImageView, nullptr);
      m_textureImageView = VK_NULL_HANDLE;
   }
   if (image_.textureImage_ != VK_NULL_HANDLE)
   {
      vmaDestroyImage(Data::vk_hAllocator, image_.textureImage_, image_.allocation_);
      image_ = {};
   }
}

Texture::Texture(TextureType type, std::string_view textureName, TextureID id,
                 const TextureProperties& props)
   : id_(id), m_type(type), textureProps_(props), m_name(std::string(textureName))
{
   auto const textureData = FileManager::LoadImageData(m_name);
   CreateTextureImage(textureData);
}

Texture::Texture(TextureType type, std::string_view textureName, TextureID id,
                 const FileManager::ImageData& data, const TextureProperties& props,
                 bool deferUpload)
   : id_(id), m_type(type), textureProps_(props), m_name(std::string(textureName))
{
   CreateTextureImage(data, deferUpload);
}

void
Texture::CreateTextureImage(const FileManager::ImageData& data, bool deferUpload)
{
   m_width = static_cast< uint32_t >(data.m_size.x);
   m_height = static_cast< uint32_t >(data.m_size.y);
   m_format =
      m_type == TextureType::DIFFUSE_MAP ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
   m_mips = static_cast< uint32_t >(std::floor(std::log2(std::max(m_width, m_height)))) + 1;

   image_ = CreateImage(m_width, m_height, m_mips, VK_SAMPLE_COUNT_1_BIT, m_format,
                        VK_IMAGE_TILING_OPTIMAL,
                        VkImageUsageFlags{VK_IMAGE_USAGE_TRANSFER_SRC_BIT}
                           | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, false);

   m_textureImageView =
      CreateImageView(image_.textureImage_, m_format, VK_IMAGE_ASPECT_COLOR_BIT, m_mips, false);

   CreateTextureSampler();
   if (!deferUpload)
   {
      UpdateTexture(data);
   }
}

void
Texture::RecordBatchUpload(VkCommandBuffer commandBuffer, VkBuffer stagingBuffer,
                           VkDeviceSize stagingOffset) const
{
   RecordTransitionImageLayout(commandBuffer, image_.textureImage_, VK_IMAGE_LAYOUT_UNDEFINED,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, m_mips);

   VkBufferImageCopy region = {};
   region.bufferOffset = stagingOffset;
   region.bufferRowLength = 0;
   region.bufferImageHeight = 0;
   region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   region.imageSubresource.mipLevel = 0;
   region.imageSubresource.baseArrayLayer = 0;
   region.imageSubresource.layerCount = 1;
   region.imageOffset = {.x = 0, .y = 0, .z = 0};
   region.imageExtent = {.width = m_width, .height = m_height, .depth = 1};

   vkCmdCopyBufferToImage(commandBuffer, stagingBuffer, image_.textureImage_,
                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

   // Transitions all mip levels to VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL.
   RecordGenerateMipmaps(commandBuffer, image_.textureImage_, m_format,
                         static_cast< int32_t >(m_width), static_cast< int32_t >(m_height), m_mips);
}

void
Texture::UpdateTexture(const FileManager::ImageData& data) const
{
   const auto byteSize =
      static_cast< size_t >(m_width) * static_cast< size_t >(m_height) * static_cast< size_t >(4);
   auto stagingBuffer = Buffer::CreateBuffer(byteSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                                | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   stagingBuffer.Map();
   memcpy(stagingBuffer.mappedMemory_, data.m_bytes.get(), byteSize);
   stagingBuffer.Unmap();

   auto* commandBuffer = Command::BeginSingleTimeCommands();
   RecordBatchUpload(commandBuffer, stagingBuffer.buffer_, 0);
   Command::EndSingleTimeCommands(commandBuffer);

   stagingBuffer.Destroy();
}

VulkanImage
Texture::CreateImage(uint32_t width, uint32_t height, uint32_t mipLevels,
                     VkSampleCountFlagBits numSamples, VkFormat format, VkImageTiling tiling,
                     VkImageUsageFlags usage, VkMemoryPropertyFlags properties, bool cubemap)
{
   VkImage image = {};
   VmaAllocation allocation = {};

   VkImageCreateInfo imageInfo = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .pNext = {},
      .flags = {},
      .imageType = VK_IMAGE_TYPE_2D,
      .format = {},
      .extent = {},
      .mipLevels = {},
      .arrayLayers = {},
      .samples = numSamples,
      .tiling = {},
      .usage = {},
      .sharingMode = {},
      .queueFamilyIndexCount = {},
      .pQueueFamilyIndices = {},
      .initialLayout = {},
   };
   imageInfo.extent.width = width;
   imageInfo.extent.height = height;
   imageInfo.extent.depth = 1;
   imageInfo.mipLevels = mipLevels;
   imageInfo.arrayLayers = 1;
   imageInfo.format = format;
   imageInfo.tiling = tiling;
   imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   imageInfo.usage = usage;
   imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   if (cubemap)
   {
      // Cube faces count as array layers in Vulkan
      imageInfo.arrayLayers = 6;
      // This flag is required for cube map images
      imageInfo.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
   }

   VmaAllocationCreateInfo allocInfo = {};
   allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
   allocInfo.requiredFlags = properties;

   VmaAllocationInfo allocationInfo;

   vk_check_error(vmaCreateImage(Data::vk_hAllocator, &imageInfo, &allocInfo, &image, &allocation,
                                 &allocationInfo),
      "failed to create image!");

   return {
      .textureImage_ = image,
      .textureImageMemory_ = allocationInfo.deviceMemory,
      .allocation_ = allocation,
   };
}

VkImageView
Texture::CreateImageView(VkImage image, VkFormat format, VkImageAspectFlags aspectFlags,
                         uint32_t mipLevels, [[maybe_unused]] bool cubemap)
{
   VkImageViewCreateInfo viewInfo = {};
   viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
   viewInfo.image = image;
   viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
   viewInfo.format = format;
   viewInfo.subresourceRange.baseMipLevel = 0;
   viewInfo.subresourceRange.levelCount = mipLevels;
   viewInfo.subresourceRange.aspectMask = aspectFlags;
   viewInfo.subresourceRange.baseArrayLayer = 0;
   viewInfo.subresourceRange.layerCount = 1;

   VkImageView imageView = {};
   vk_check_error(vkCreateImageView(Data::vk_device, &viewInfo, nullptr, &imageView),
                  "Failed to create texture image view!");

   return imageView;
}

VkSampler
Texture::CreateSampler(uint32_t mipLevels, const TextureProperties& props)
{
   VkSampler sampler = {};

   VkPhysicalDeviceProperties properties = {};
   vkGetPhysicalDeviceProperties(Data::vk_physicalDevice, &properties);

   VkSamplerCreateInfo samplerInfo = {};
   samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
   samplerInfo.magFilter = props.magFilter;
   samplerInfo.minFilter = props.minFilter;
   samplerInfo.addressModeU = props.modeU;
   samplerInfo.addressModeV = props.modeV;
   samplerInfo.addressModeW = props.modeW;
   samplerInfo.anisotropyEnable = VK_TRUE;
   samplerInfo.maxAnisotropy = properties.limits.maxSamplerAnisotropy;
   samplerInfo.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
   samplerInfo.unnormalizedCoordinates = VK_FALSE;
   samplerInfo.compareEnable = VK_FALSE;
   samplerInfo.compareOp = VK_COMPARE_OP_ALWAYS;
   samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
   samplerInfo.minLod = 0.0f;
   samplerInfo.maxLod = static_cast< float >(mipLevels);
   samplerInfo.mipLodBias = 0.0f;

   vk_check_error(vkCreateSampler(Data::vk_device, &samplerInfo, nullptr, &sampler),
                  "Failed to create texture sampler!");

   return sampler;
}

void
Texture::RecordGenerateMipmaps(VkCommandBuffer commandBuffer, VkImage image, VkFormat imageFormat,
                               int32_t texWidth, int32_t texHeight, uint32_t mipLevels)
{
   // Check if image format supports linear blitting
   VkFormatProperties formatProperties = {};
   vkGetPhysicalDeviceFormatProperties(Data::vk_physicalDevice, imageFormat, &formatProperties);

   if (!(formatProperties.optimalTilingFeatures
         & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT))
   {
      utils::Assert(false, "Texture image format does not support linear blitting!");
   }

   VkImageMemoryBarrier barrier = {};
   barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
   barrier.image = image;
   barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   barrier.subresourceRange.baseArrayLayer = 0;
   barrier.subresourceRange.layerCount = 1;
   barrier.subresourceRange.levelCount = 1;

   auto mipWidth = texWidth;
   auto mipHeight = texHeight;

   for (uint32_t i = 1; i < mipLevels; i++)
   {
      barrier.subresourceRange.baseMipLevel = i - 1;
      barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
      barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;

      vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

      VkImageBlit blit = {};
      blit.srcOffsets[0] = {.x = 0, .y = 0, .z = 0};
      blit.srcOffsets[1] = {.x = mipWidth, .y = mipHeight, .z = 1};
      blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      blit.srcSubresource.mipLevel = i - 1;
      blit.srcSubresource.baseArrayLayer = 0;
      blit.srcSubresource.layerCount = 1;
      blit.dstOffsets[0] = {.x = 0, .y = 0, .z = 0};
      blit.dstOffsets[1] = {
         .x = mipWidth > 1 ? mipWidth / 2 : 1,
         .y = mipHeight > 1 ? mipHeight / 2 : 1,
         .z = 1,
      };
      blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      blit.dstSubresource.mipLevel = i;
      blit.dstSubresource.baseArrayLayer = 0;
      blit.dstSubresource.layerCount = 1;

      vkCmdBlitImage(commandBuffer, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image,
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);

      barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
      barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

      vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                           &barrier);

      if (mipWidth > 1)
      {
         mipWidth /= 2;
      }

      if (mipHeight > 1)
      {
         mipHeight /= 2;
      }
   }

   barrier.subresourceRange.baseMipLevel = mipLevels - 1;
   barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
   barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
   barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
   barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

   vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
                        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                        &barrier);
}

void
Texture::GenerateMipmaps(VkImage image, VkFormat imageFormat, int32_t texWidth, int32_t texHeight,
                         uint32_t mipLevels)
{
   VkCommandBuffer commandBuffer = Command::BeginSingleTimeCommands();
   RecordGenerateMipmaps(commandBuffer, image, imageFormat, texWidth, texHeight, mipLevels);
   Command::EndSingleTimeCommands(commandBuffer);
}

VkDescriptorSet
Texture::CreateDescriptorSet(VkSampler sampler, VkImageView image_view, VkImageLayout image_layout,
                             VkDescriptorPool pool, VkDescriptorSetLayout layout)
{
   // Create Descriptor Set:
   VkDescriptorSet descriptor_set = {};
   {
      VkDescriptorSetAllocateInfo alloc_info = {};
      alloc_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
      alloc_info.descriptorPool = pool;
      alloc_info.descriptorSetCount = 1;
      alloc_info.pSetLayouts = &layout;
      vk_check_error(vkAllocateDescriptorSets(Data::vk_device, &alloc_info, &descriptor_set), "");
   }

   // Update the Descriptor Set:
   {
      std::array< VkDescriptorImageInfo, 1 > desc_image = {};
      desc_image.at(0).sampler = sampler;
      desc_image.at(0).imageView = image_view;
      desc_image.at(0).imageLayout = image_layout;
      std::array< VkWriteDescriptorSet, 1 > write_desc = {};
      write_desc.at(0).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      write_desc.at(0).dstSet = descriptor_set;
      write_desc.at(0).descriptorCount = 1;
      write_desc.at(0).descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      write_desc.at(0).pImageInfo = desc_image.data();
      vkUpdateDescriptorSets(Data::vk_device, 1, write_desc.data(), 0, nullptr);
   }
   return descriptor_set;
}

std::pair< VkImageView, VkSampler >
Texture::GetImageViewAndSampler() const
{
   return {m_textureImageView, m_textureSampler};
}

VkImageView
Texture::GetImageView() const
{
   return m_textureImageView;
}

TextureType
Texture::GetType() const
{
   return m_type;
}

const std::string&
Texture::GetName() const
{
   return m_name;
}

VkImage
Texture::GetImage() const
{
   return image_.textureImage_;
}

TextureID
Texture::GetID() const
{
   return id_;
}

void
Texture::CreateTextureSampler()
{
   m_textureSampler = CreateSampler(m_mips, textureProps_);
}

void
Texture::CopyBufferToImage(VkImage image, uint32_t texWidth, uint32_t texHeight,
                           const uint8_t* data)
{
   VkBufferImageCopy region = {};
   region.bufferOffset = 0;
   region.bufferRowLength = 0;
   region.bufferImageHeight = 0;
   region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   region.imageSubresource.mipLevel = 0;
   region.imageSubresource.baseArrayLayer = 0;
   region.imageSubresource.layerCount = 1;
   region.imageOffset = {.x = 0, .y = 0, .z = 0};
   region.imageExtent = {.width = texWidth, .height = texHeight, .depth = 1};

   const auto size =
      static_cast< size_t >(texWidth) * static_cast< size_t >(texHeight) * static_cast< size_t >(4);
   Buffer::CopyDataToImageWithStaging(image, data, size, {region});
}

void
Texture::CopyBufferToCubemapImage(VkImage image, uint32_t texWidth, uint32_t texHeight,
                                  const uint8_t* data)
{
   constexpr auto num_faces = 6;
   const auto single_face_size =
      static_cast< size_t >(4) * static_cast< size_t >(texWidth) * static_cast< size_t >(texHeight);
   const auto total_buffer_size = num_faces * single_face_size;

   // Setup buffer copy regions for each face
   std::vector< VkBufferImageCopy > bufferCopyRegions;

   for (uint32_t face = 0; face < 6; ++face)
   {
      VkBufferImageCopy bufferCopyRegion = {};
      bufferCopyRegion.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      bufferCopyRegion.imageSubresource.mipLevel = 0;
      bufferCopyRegion.imageSubresource.baseArrayLayer = face;
      bufferCopyRegion.imageSubresource.layerCount = 1;
      bufferCopyRegion.imageExtent.width = texWidth;
      bufferCopyRegion.imageExtent.height = texHeight;
      bufferCopyRegion.imageExtent.depth = 1;
      bufferCopyRegion.bufferOffset = face * single_face_size;

      bufferCopyRegions.push_back(bufferCopyRegion);
   }

   Texture::TransitionImageLayout(image, VK_IMAGE_LAYOUT_UNDEFINED,
                                  VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, true);

   Buffer::CopyDataToImageWithStaging(image, data, total_buffer_size, bufferCopyRegions);

   Texture::TransitionImageLayout(image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 1, true);
}

void
Texture::RecordTransitionImageLayout(VkCommandBuffer commandBuffer, VkImage image,
                                     VkImageLayout oldLayout, VkImageLayout newLayout,
                                     uint32_t mipLevels, bool cubemap)
{
   VkImageMemoryBarrier barrier = {};
   barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
   barrier.oldLayout = oldLayout;
   barrier.newLayout = newLayout;
   barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   barrier.image = image;
   barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   barrier.subresourceRange.baseMipLevel = 0;
   barrier.subresourceRange.levelCount = mipLevels;
   barrier.subresourceRange.baseArrayLayer = 0;
   barrier.subresourceRange.layerCount = not cubemap ? 1 : 6;

   VkPipelineStageFlags sourceStage = {};
   VkPipelineStageFlags destinationStage = {};

   if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED && newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
   {
      barrier.srcAccessMask = 0;
      barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;

      sourceStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
      destinationStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
   }
   else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
            && newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
   {
      barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

      sourceStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
      destinationStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
   }
   else
   {
      utils::Assert(false, "Unsupported layout transition!");
   }

   vkCmdPipelineBarrier(commandBuffer, sourceStage, destinationStage, 0, 0, nullptr, 0, nullptr, 1,
                        &barrier);
}

void
Texture::TransitionImageLayout(VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                               uint32_t mipLevels, bool cubemap)
{
   VkCommandBuffer commandBuffer = Command::BeginSingleTimeCommands();
   RecordTransitionImageLayout(commandBuffer, image, oldLayout, newLayout, mipLevels, cubemap);
   Command::EndSingleTimeCommands(commandBuffer);
}

/**************************************************************************************************
 *************************************** TEXTURE LIBRARY ******************************************
 *************************************************************************************************/
void
TextureLibrary::PreloadTextures(const std::vector< TextureLoadRequest >& requests)
{
   std::vector< TextureLoadRequest > pending;
   std::unordered_set< std::string > seen;
   pending.reserve(requests.size());

   const uint32_t remainingSlots =
      std::cmp_less(currentID_, MAX_NUM_TEXTURES)
         ? (MAX_NUM_TEXTURES - static_cast< uint32_t >(currentID_))
         : 0U;

   for (const auto& req : requests)
   {
      if (pending.size() >= remainingSlots)
      {
         break;
      }
      if (req.name.empty() || s_loadedTextures.contains(req.name) || !seen.insert(req.name).second)
      {
         continue;
      }
      pending.push_back(req);
   }

   if (pending.empty())
   {
      return;
   }

   SCOPED_TIMER(fmt::format("Parallel preloading {} textures", pending.size()));

   const size_t hardwareThreads = std::max< size_t >(1U, std::thread::hardware_concurrency());
   const size_t workerCount = std::min(pending.size(), hardwareThreads);
   ThreadPool decodePool(workerCount);

   constexpr size_t MAX_DECODE_BATCH = 16U;
   constexpr VkDeviceSize MAX_STAGING_BYTES = 64ULL * 1024ULL * 1024ULL;

   size_t nextIndex = 0;
   while (nextIndex < pending.size())
   {
      const size_t batchEnd = std::min(pending.size(), nextIndex + MAX_DECODE_BATCH);
      const size_t batchCount = batchEnd - nextIndex;

      std::vector< std::future< FileManager::ImageData > > decodedFutures;
      decodedFutures.reserve(batchCount);
      for (size_t i = nextIndex; i < batchEnd; ++i)
      {
         const auto name = pending.at(i).name;
         decodedFutures.push_back(decodePool.enqueue([name] {
            LOOPER_PROFILE_SCOPE_CAT("Decode PNG", ProfileCategory::IO);
            return FileManager::LoadImageData(name);
         }));
      }

      std::vector< FileManager::ImageData > decodedImages;
      decodedImages.reserve(batchCount);
      std::ranges::transform(decodedFutures, std::back_inserter(decodedImages),
                             [](auto& future) { return future.get(); });

      // Upload decoded images in staging chunks <= MAX_STAGING_BYTES with one GPU submit per chunk.
      size_t chunkStart = 0;
      while (chunkStart < batchCount)
      {
         VkDeviceSize totalStagingBytes = 0;
         std::vector< VkDeviceSize > offsets;
         size_t chunkEnd = chunkStart;

         while (chunkEnd < batchCount)
         {
            const auto& img = decodedImages.at(chunkEnd);
            const VkDeviceSize imgBytes = static_cast< VkDeviceSize >(img.m_size.x)
                                          * static_cast< VkDeviceSize >(img.m_size.y) * 4ULL;
            if (chunkEnd > chunkStart && (totalStagingBytes + imgBytes) > MAX_STAGING_BYTES)
            {
               break;
            }
            offsets.push_back(totalStagingBytes);
            totalStagingBytes += imgBytes;
            ++chunkEnd;
         }

         auto stagingBuffer = Buffer::CreateBuffer(totalStagingBytes,
                                                   VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                                      | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
         stagingBuffer.Map();
         auto* stagingDst = static_cast< uint8_t* >(stagingBuffer.mappedMemory_);

         std::vector< const Texture* > createdTextures;
         createdTextures.reserve(chunkEnd - chunkStart);

         for (size_t j = chunkStart; j < chunkEnd; ++j)
         {
            const auto& req = pending.at(nextIndex + j);
            const auto& img = decodedImages.at(j);
            const size_t imgBytes =
               static_cast< size_t >(img.m_size.x) * static_cast< size_t >(img.m_size.y) * 4U;
            memcpy(stagingDst + offsets.at(j - chunkStart), img.m_bytes.get(), imgBytes);

            auto [it, _] = s_loadedTextures.emplace(
               req.name, Texture{req.type, req.name, currentID_++, img, req.props, true});
            viewSamplerPairs_.push_back(it->second.GetImageViewAndSampler());
            createdTextures.push_back(&it->second);
         }

         stagingBuffer.Unmap();

         {
            LOOPER_PROFILE_SCOPE_CAT("GPU Texture Batch Upload", ProfileCategory::Render);
            auto* commandBuffer = Command::BeginSingleTimeCommands();
            for (size_t k = 0; k < createdTextures.size(); ++k)
            {
               createdTextures.at(k)->RecordBatchUpload(commandBuffer, stagingBuffer.buffer_,
                                                        offsets.at(k));
            }
            Command::EndSingleTimeCommands(commandBuffer);
         }
         stagingBuffer.Destroy();

         chunkStart = chunkEnd;
      }

      nextIndex = batchEnd;
   }

   UpdateDescriptors();
}

const Texture*
TextureLibrary::GetTexture(TextureType type, const std::string& textureName)
{
   if (!s_loadedTextures.contains(textureName))
   {
      SCOPED_TIMER(fmt::format("Texture: {} not found in library. Loading it", textureName));
      LoadTexture(type, textureName);
   }

   return &s_loadedTextures[textureName];
}

const Texture*
TextureLibrary::GetTexture(const std::string& textureName)
{
   return GetTexture(TextureType::DIFFUSE_MAP, textureName);
}

Texture*
TextureLibrary::GetTexture(const TextureID id)
{
   for (auto& texture : s_loadedTextures)
   {
      if (texture.second.GetID() == id)
      {
         return &texture.second;
      }
   }

   utils::Assert(true, fmt::format("TextureLibrary::GetTexture (With TextureID = {}) failed! "
                                   "Requested texture ID is not present!\n",
                                   id));

   return nullptr;
}

const Texture*
TextureLibrary::CreateTexture(TextureType type, const std::string& textureName,
                              const TextureProperties& props)
{
   if (!s_loadedTextures.contains(textureName))
   {
      SCOPED_TIMER(fmt::format("Creating texture {}", textureName));
      LoadTexture(type, textureName, props);
   }
   else
   {
      Logger::Debug("Texture {} already loaded!", textureName);
   }

   return &s_loadedTextures.at(textureName);
}

const Texture*
TextureLibrary::CreateTexture(TextureType type, const std::string& textureName,
                              const FileManager::ImageData& data, const TextureProperties& props)
{
   if (!s_loadedTextures.contains(textureName))
   {
      SCOPED_TIMER(fmt::format("Creating texture {}", textureName));
      LoadTexture(type, textureName, data, props);
   }
   else
   {
      Logger::Debug("Texture {} already loaded!", textureName);
   }

   return &s_loadedTextures.at(textureName);
}

void
TextureLibrary::Clear()
{
   for (auto& [name, texture] : s_loadedTextures)
   {
      (void)name;
      texture.Destroy();
   }
   s_loadedTextures.clear();
   viewSamplerPairs_.clear();
   currentID_ = 0;
}

void
TextureLibrary::LoadTexture(TextureType type, std::string_view textureName,
                            const TextureProperties& props)
{
   s_loadedTextures[std::string{textureName}] = {type, textureName, currentID_++, props};
   const auto& tex = s_loadedTextures[std::string{textureName}];
   viewSamplerPairs_.push_back(tex.GetImageViewAndSampler());

   UpdateDescriptors();
}

void
TextureLibrary::LoadTexture(TextureType type, std::string_view textureName,
                            const FileManager::ImageData& data, const TextureProperties& props)
{
   s_loadedTextures[std::string{textureName}] = {type, textureName, currentID_++, data, props};
   const auto& tex = s_loadedTextures[std::string{textureName}];
   viewSamplerPairs_.push_back(tex.GetImageViewAndSampler());

   UpdateDescriptors();
}

const std::vector< std::pair< VkImageView, VkSampler > >&
TextureLibrary::GetViewSamplerPairs()
{
   return viewSamplerPairs_;
}

uint32_t
TextureLibrary::GetNumTextures()
{
   return static_cast< uint32_t >(currentID_);
}

bool
TextureLibrary::HasTexture(const std::string& textureName)
{
   return s_loadedTextures.contains(textureName);
}

} // namespace looper::renderer
