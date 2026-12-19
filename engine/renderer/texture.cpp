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
   alphaMask_ = {};
}

Texture::Texture(TextureType type, std::string_view textureName, TextureID id,
                 const TextureProperties& props)
   : id_(id), m_type(type), textureProps_(props), m_name(std::string(textureName))
{
   const int32_t desiredChannels = m_type == TextureType::HEIGHT_MAP ? 1 : 4;
   auto const textureData = FileManager::LoadImageData(m_name, desiredChannels);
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
   if (m_type == TextureType::HEIGHT_MAP)
   {
      m_format = data.m_channels == 1 ? VK_FORMAT_R8_UNORM : VK_FORMAT_R8G8B8A8_UNORM;
      m_bytesPerPixel = data.m_channels == 1 ? 1U : 4U;
      m_mips = 1U;
      textureProps_.magFilter = VK_FILTER_NEAREST;
      textureProps_.minFilter = VK_FILTER_NEAREST;
   }
   else
   {
      m_format =
         m_type == TextureType::DIFFUSE_MAP ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
      m_bytesPerPixel = 4U;
      m_mips = static_cast< uint32_t >(std::floor(std::log2(std::max(m_width, m_height)))) + 1;
   }

   if (m_type == TextureType::DIFFUSE_MAP && m_name != "Collision")
   {
      alphaMask_ = AlphaMask::FromRgba(data.m_bytes.get(), m_width, m_height);
   }

   image_ = CreateImage(m_width, m_height, m_mips, VK_SAMPLE_COUNT_1_BIT, m_format,
                        VK_IMAGE_TILING_OPTIMAL,
                        VkImageUsageFlags{VK_IMAGE_USAGE_TRANSFER_SRC_BIT}
                           | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

   m_textureImageView =
      CreateImageView(image_.textureImage_, m_format, VK_IMAGE_ASPECT_COLOR_BIT, m_mips);

   CreateTextureSampler();
   if (!deferUpload)
   {
      UploadTextureData(data);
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
Texture::UploadTextureData(const FileManager::ImageData& data) const
{
   const auto byteSize = static_cast< size_t >(m_width) * static_cast< size_t >(m_height)
                         * static_cast< size_t >(m_bytesPerPixel);
   auto stagingBuffer = Buffer::CreateBuffer(byteSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                                | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   memcpy(stagingBuffer.mappedMemory_, data.m_bytes.get(), byteSize);

   auto* commandBuffer = Command::BeginSingleTimeCommands();
   RecordBatchUpload(commandBuffer, stagingBuffer.buffer_, 0);
   Command::EndSingleTimeCommands(commandBuffer);

   stagingBuffer.Destroy();
}

void
Texture::UpdateTexture(const FileManager::ImageData& data)
{
   if (data.m_bytes == nullptr || data.m_size.x <= 0 || data.m_size.y <= 0)
   {
      return;
   }

   const auto newWidth = static_cast< uint32_t >(data.m_size.x);
   const auto newHeight = static_cast< uint32_t >(data.m_size.y);
   if (newWidth != m_width || newHeight != m_height)
   {
      vkDeviceWaitIdle(Data::vk_device);
      Destroy();
      CreateTextureImage(data, false);
      TextureLibrary::RefreshTextureDescriptor(id_);
      return;
   }

   UploadTextureData(data);
}

VulkanImage
Texture::CreateImage(uint32_t width, uint32_t height, uint32_t mipLevels,
                     VkSampleCountFlagBits numSamples, VkFormat format, VkImageTiling tiling,
                     VkImageUsageFlags usage, VkMemoryPropertyFlags properties)
{
   VkImage image = VK_NULL_HANDLE;
   VmaAllocation allocation = VK_NULL_HANDLE;

   const VkImageCreateInfo imageInfo = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .pNext = {},
      .flags = {},
      .imageType = VK_IMAGE_TYPE_2D,
      .format = format,
      .extent = {.width = width, .height = height, .depth = 1},
      .mipLevels = mipLevels,
      .arrayLayers = 1,
      .samples = numSamples,
      .tiling = tiling,
      .usage = usage,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
      .queueFamilyIndexCount = {},
      .pQueueFamilyIndices = {},
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
   };

   VmaAllocationCreateInfo allocInfo = {};
   allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
   allocInfo.requiredFlags = properties;

   vk_check_error(
      vmaCreateImage(Data::vk_hAllocator, &imageInfo, &allocInfo, &image, &allocation, nullptr),
      "failed to create image!");

   return {
      .textureImage_ = image,
      .allocation_ = allocation,
   };
}

VkImageView
Texture::CreateImageView(VkImage image, VkFormat format, VkImageAspectFlags aspectFlags,
                         uint32_t mipLevels)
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

   auto mipWidth = texWidth;
   auto mipHeight = texHeight;

   for (uint32_t i = 1; i < mipLevels; i++)
   {
      Command::TransitionImage(commandBuffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                               VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_BLIT_BIT,
                               VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_ASPECT_COLOR_BIT, i - 1, 1);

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

      Command::TransitionImage(commandBuffer, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                               VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                               i - 1, 1);

      if (mipWidth > 1)
      {
         mipWidth /= 2;
      }

      if (mipHeight > 1)
      {
         mipHeight /= 2;
      }
   }

   Command::TransitionImage(commandBuffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                            VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                            mipLevels - 1, 1);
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

const AlphaMask&
Texture::GetAlphaMask() const
{
   return alphaMask_;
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
Texture::RecordTransitionImageLayout(VkCommandBuffer commandBuffer, VkImage image,
                                     VkImageLayout oldLayout, VkImageLayout newLayout,
                                     uint32_t mipLevels)
{
   if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED && newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
   {
      Command::TransitionImage(commandBuffer, image, oldLayout, newLayout, VK_PIPELINE_STAGE_2_NONE,
                               VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COPY_BIT,
                               VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_ASPECT_COLOR_BIT, 0,
                               mipLevels);
   }
   else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
            && newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
   {
      Command::TransitionImage(commandBuffer, image, oldLayout, newLayout,
                               VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_ASPECT_COLOR_BIT, 0,
                               mipLevels);
   }
   else
   {
      utils::Assert(false, "Unsupported layout transition!");
   }
}

void
Texture::TransitionImageLayout(VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                               uint32_t mipLevels)
{
   VkCommandBuffer commandBuffer = Command::BeginSingleTimeCommands();
   RecordTransitionImageLayout(commandBuffer, image, oldLayout, newLayout, mipLevels);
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
         const int32_t desiredChannels = pending.at(i).type == TextureType::HEIGHT_MAP ? 1 : 4;
         decodedFutures.push_back(decodePool.enqueue([name, desiredChannels] {
            LOOPER_PROFILE_SCOPE_CAT("Decode PNG", ProfileCategory::IO);
            return FileManager::LoadImageData(name, desiredChannels);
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
            const VkDeviceSize channels = img.m_channels == 1 ? 1ULL : 4ULL;
            const VkDeviceSize imgBytes = static_cast< VkDeviceSize >(img.m_size.x)
                                          * static_cast< VkDeviceSize >(img.m_size.y) * channels;
            const VkDeviceSize alignedOffset = (totalStagingBytes + 3ULL) & ~3ULL;
            if (chunkEnd > chunkStart && (alignedOffset + imgBytes) > MAX_STAGING_BYTES)
            {
               break;
            }
            offsets.push_back(alignedOffset);
            totalStagingBytes = alignedOffset + imgBytes;
            ++chunkEnd;
         }

         auto stagingBuffer = Buffer::CreateBuffer(totalStagingBytes,
                                                   VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                                      | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
         auto* stagingDst = static_cast< uint8_t* >(stagingBuffer.mappedMemory_);

         std::vector< const Texture* > createdTextures;
         createdTextures.reserve(chunkEnd - chunkStart);

         for (size_t j = chunkStart; j < chunkEnd; ++j)
         {
            const auto& req = pending.at(nextIndex + j);
            const auto& img = decodedImages.at(j);
            const size_t channels = img.m_channels == 1 ? 1U : 4U;
            const size_t imgBytes =
               static_cast< size_t >(img.m_size.x) * static_cast< size_t >(img.m_size.y) * channels;
            memcpy(stagingDst + offsets.at(j - chunkStart), img.m_bytes.get(), imgBytes);

            auto [it, _] = s_loadedTextures.emplace(
               req.name, Texture{req.type, req.name, currentID_++, img, req.props, true});
            texturesById_.push_back(&it->second);
            viewSamplerPairs_.push_back(it->second.GetImageViewAndSampler());
            createdTextures.push_back(&it->second);
         }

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
   if (const auto it = s_loadedTextures.find(textureName); it != s_loadedTextures.end())
   {
      return &it->second;
   }

   SCOPED_TIMER(fmt::format("Texture: {} not found in library. Loading it", textureName));
   LoadTexture(type, textureName);
   return &s_loadedTextures.at(textureName);
}

const Texture*
TextureLibrary::GetTexture(const std::string& textureName)
{
   return GetTexture(TextureType::DIFFUSE_MAP, textureName);
}

Texture*
TextureLibrary::GetTexture(const TextureID id)
{
   if (id >= 0 && static_cast< size_t >(id) < texturesById_.size())
   {
      auto* const texture = texturesById_.at(static_cast< size_t >(id));
      if (texture != nullptr)
      {
         return texture;
      }
   }

   utils::Assert(false, fmt::format("TextureLibrary::GetTexture (With TextureID = {}) failed! "
                                    "Requested texture ID is not present!\n",
                                    id));

   return nullptr;
}

const Texture*
TextureLibrary::CreateTexture(TextureType type, const std::string& textureName,
                              const TextureProperties& props)
{
   if (const auto it = s_loadedTextures.find(textureName); it != s_loadedTextures.end())
   {
      Logger::Debug("Texture {} already loaded!", textureName);
      return &it->second;
   }

   SCOPED_TIMER(fmt::format("Creating texture {}", textureName));
   LoadTexture(type, textureName, props);
   return &s_loadedTextures.at(textureName);
}

const Texture*
TextureLibrary::CreateTexture(TextureType type, const std::string& textureName,
                              const FileManager::ImageData& data, const TextureProperties& props)
{
   if (const auto it = s_loadedTextures.find(textureName); it != s_loadedTextures.end())
   {
      Logger::Debug("Texture {} already loaded; updating contents.", textureName);
      it->second.UpdateTexture(data);
      return &it->second;
   }

   SCOPED_TIMER(fmt::format("Creating texture {}", textureName));
   LoadTexture(type, textureName, data, props);
   return &s_loadedTextures.at(textureName);
}

void
TextureLibrary::RefreshTextureDescriptor(TextureID id)
{
   if (id >= 0 && static_cast< size_t >(id) < texturesById_.size()
       && static_cast< size_t >(id) < viewSamplerPairs_.size())
   {
      const auto* const texture = texturesById_.at(static_cast< size_t >(id));
      if (texture != nullptr)
      {
         viewSamplerPairs_.at(static_cast< size_t >(id)) = texture->GetImageViewAndSampler();
         UpdateDescriptors();
      }
   }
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
   texturesById_.clear();
   viewSamplerPairs_.clear();
   normalMapPathCache_.clear();
   heightMapPathCache_.clear();
   currentID_ = 0;
}

void
TextureLibrary::LoadTexture(TextureType type, std::string_view textureName,
                            const TextureProperties& props)
{
   auto [it, _] = s_loadedTextures.emplace(std::string{textureName},
                                           Texture{type, textureName, currentID_++, props});
   texturesById_.push_back(&it->second);
   viewSamplerPairs_.push_back(it->second.GetImageViewAndSampler());

   UpdateDescriptors();
}

void
TextureLibrary::LoadTexture(TextureType type, std::string_view textureName,
                            const FileManager::ImageData& data, const TextureProperties& props)
{
   auto [it, _] = s_loadedTextures.emplace(std::string{textureName},
                                           Texture{type, textureName, currentID_++, data, props});
   texturesById_.push_back(&it->second);
   viewSamplerPairs_.push_back(it->second.GetImageViewAndSampler());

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

bool
TextureLibrary::HasCachedNormalMapPath(const std::string& diffuseName)
{
   return normalMapPathCache_.contains(diffuseName);
}

std::string
TextureLibrary::GetCachedNormalMapPath(const std::string& diffuseName)
{
   if (const auto it = normalMapPathCache_.find(diffuseName); it != normalMapPathCache_.end())
   {
      return it->second;
   }
   return {};
}

void
TextureLibrary::CacheNormalMapPath(const std::string& diffuseName, std::string normalPath)
{
   normalMapPathCache_.insert_or_assign(diffuseName, std::move(normalPath));
}

bool
TextureLibrary::HasCachedHeightMapPath(const std::string& diffuseName)
{
   return heightMapPathCache_.contains(diffuseName);
}

std::string
TextureLibrary::GetCachedHeightMapPath(const std::string& diffuseName)
{
   if (const auto it = heightMapPathCache_.find(diffuseName); it != heightMapPathCache_.end())
   {
      return it->second;
   }
   return {};
}

void
TextureLibrary::CacheHeightMapPath(const std::string& diffuseName, std::string heightPath)
{
   heightMapPathCache_.insert_or_assign(diffuseName, std::move(heightPath));
}

} // namespace looper::renderer
