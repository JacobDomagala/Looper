#pragma once

#include "file_manager.hpp"
#include "game/collision.hpp"
#include "types.hpp"

#include <unordered_map>
#include <vector>

#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>

namespace looper::renderer {

struct TextureProperties
{
   VkFilter magFilter = VK_FILTER_LINEAR;
   VkFilter minFilter = VK_FILTER_LINEAR;

   VkSamplerAddressMode modeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
   VkSamplerAddressMode modeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
   VkSamplerAddressMode modeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
};

struct VulkanImage
{
   VkImage textureImage_ = VK_NULL_HANDLE;
   VmaAllocation allocation_ = VK_NULL_HANDLE;
};

class Texture
{
 public:
   Texture(TextureType type, std::string_view textureName, TextureID id,
           const TextureProperties& props = {});
   Texture(TextureType type, std::string_view textureName, TextureID id,
           const FileManager::ImageData& data, const TextureProperties& props = {},
           bool deferUpload = false);

   Texture() = default;

   void
   Destroy();

   void
   UpdateTexture(const FileManager::ImageData& data);

   void
   RecordBatchUpload(VkCommandBuffer commandBuffer, VkBuffer stagingBuffer,
                     VkDeviceSize stagingOffset) const;

   static VulkanImage
   CreateImage(uint32_t width, uint32_t height, uint32_t mipLevels,
               VkSampleCountFlagBits numSamples, VkFormat format, VkImageTiling tiling,
               VkImageUsageFlags usage, VkMemoryPropertyFlags properties);

   static void
   GenerateMipmaps(VkImage image, VkFormat imageFormat, int32_t texWidth, int32_t texHeight,
                   uint32_t mipLevels);

   static void
   RecordGenerateMipmaps(VkCommandBuffer commandBuffer, VkImage image, VkFormat imageFormat,
                         int32_t texWidth, int32_t texHeight, uint32_t mipLevels);

   static VkImageView
   CreateImageView(VkImage image, VkFormat format, VkImageAspectFlags aspectFlags,
                   uint32_t mipLevels);

   static VkSampler
   CreateSampler(uint32_t mipLevels = 1, const TextureProperties& props = {});

   static void
   TransitionImageLayout(VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                         uint32_t mipLevels);

   static void
   RecordTransitionImageLayout(VkCommandBuffer commandBuffer, VkImage image,
                               VkImageLayout oldLayout, VkImageLayout newLayout,
                               uint32_t mipLevels);

   static void
   CopyBufferToImage(VkImage image, uint32_t texWidth, uint32_t texHeight, const uint8_t* data);

   static VkDescriptorSet
   CreateDescriptorSet(VkSampler sampler, VkImageView image_view, VkImageLayout image_layout,
                       VkDescriptorPool pool, VkDescriptorSetLayout layout);

   [[nodiscard]] std::pair< VkImageView, VkSampler >
   GetImageViewAndSampler() const;

   [[nodiscard]] VkImageView
   GetImageView() const;

   void
   CreateTextureSampler();

   [[nodiscard]] TextureType
   GetType() const;

   [[nodiscard]] const std::string&
   GetName() const;

   [[nodiscard]] VkImage
   GetImage() const;

   [[nodiscard]] TextureID
   GetID() const;

   [[nodiscard]] const AlphaMask&
   GetAlphaMask() const;

 private:
   void
   CreateTextureImage(const FileManager::ImageData& data, bool deferUpload = false);

   void
   UploadTextureData(const FileManager::ImageData& data) const;

 private:
   TextureID id_ = {};
   TextureType m_type = {};
   VulkanImage image_ = {};
   VkImageView m_textureImageView = {};
   VkSampler m_textureSampler = {};
   TextureProperties textureProps_ = {};
   VkFormat m_format = {};
   uint32_t m_bytesPerPixel = 4;
   uint32_t m_mips = {};
   uint32_t m_width = {};
   uint32_t m_height = {};
   std::string m_name = "default_texture_name";
   AlphaMask alphaMask_;
};

struct TextureLoadRequest
{
   TextureType type = TextureType::DIFFUSE_MAP;
   std::string name;
   TextureProperties props = {};
};

class TextureLibrary
{
 public:
   static void
   PreloadTextures(const std::vector< TextureLoadRequest >& requests);

   static const Texture*
   GetTexture(TextureType type, const std::string& textureName);

   static const Texture*
   GetTexture(const std::string& textureName);

   static Texture*
   GetTexture(const TextureID id);

   static const Texture*
   CreateTexture(TextureType type, const std::string& textureName,
                 const TextureProperties& props = {});

   static const Texture*
   CreateTexture(TextureType type, const std::string& textureName,
                 const FileManager::ImageData& data, const TextureProperties& props = {});

   static const std::vector< std::pair< VkImageView, VkSampler > >&
   GetViewSamplerPairs();

   [[nodiscard]] static uint32_t
   GetNumTextures();

   [[nodiscard]] static bool
   HasTexture(const std::string& textureName);

   [[nodiscard]] static std::string
   GetCachedNormalMapPath(const std::string& diffuseName);

   static void
   CacheNormalMapPath(const std::string& diffuseName, std::string normalPath);

   [[nodiscard]] static bool
   HasCachedNormalMapPath(const std::string& diffuseName);

   [[nodiscard]] static std::string
   GetCachedHeightMapPath(const std::string& diffuseName);

   static void
   CacheHeightMapPath(const std::string& diffuseName, std::string heightPath);

   [[nodiscard]] static bool
   HasCachedHeightMapPath(const std::string& diffuseName);

   static void
   RefreshTextureDescriptor(TextureID id);

   static void
   Clear();

 private:
   static void
   LoadTexture(TextureType type, std::string_view textureName, const TextureProperties& props = {});

   static void
   LoadTexture(TextureType type, std::string_view textureName, const FileManager::ImageData& data,
               const TextureProperties& props = {});

 private:
   static inline std::unordered_map< std::string, Texture > s_loadedTextures = {};
   static inline std::vector< Texture* > texturesById_ = {};
   static inline std::vector< std::pair< VkImageView, VkSampler > > viewSamplerPairs_ = {};
   static inline std::unordered_map< std::string, std::string > normalMapPathCache_ = {};
   static inline std::unordered_map< std::string, std::string > heightMapPathCache_ = {};
   static inline TextureID currentID_ = 0;
};

} // namespace looper::renderer
