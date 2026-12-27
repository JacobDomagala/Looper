#pragma once

#include "buffer.hpp"
#include "lighting.hpp"

#include <array>
#include <glm/glm.hpp>
#include <vk_mem_alloc.h>
#include <vulkan/vulkan.h>

namespace looper::renderer {

struct RenderData;
class GpuProfiler;

// Owned by one application/swapchain. Each frame slot owns all of its working images;
// optional single-frame bounce GI reprojects from a dedicated synchronized history image.
class RadianceCascades
{
 public:
   void
   Create(const RenderData& renderData);
   void
   Destroy(); // Caller must wait for the device before destroying resources.
   void
   Record(VkCommandBuffer commandBuffer, const RenderData& renderData, uint32_t frameIndex,
          GpuProfiler* gpuProfiler = nullptr);
   [[nodiscard]] VkDescriptorImageInfo
   GetIrradiance(uint32_t frame) const;
   [[nodiscard]] VkDescriptorImageInfo
   GetIrradianceDirX(uint32_t frame) const;
   [[nodiscard]] VkDescriptorImageInfo
   GetIrradianceDirY(uint32_t frame) const;
   // Available for debug captures/readback after Record has completed.
   [[nodiscard]] VkImage
   GetIrradianceImage(uint32_t frame) const;
   [[nodiscard]] VkImage
   GetIrradianceDirXImage(uint32_t frame) const;
   [[nodiscard]] VkImage
   GetIrradianceDirYImage(uint32_t frame) const;

 private:
   struct Image
   {
      VkImage image = VK_NULL_HANDLE;
      VkImageView view = VK_NULL_HANDLE;
      VmaAllocation allocation = VK_NULL_HANDLE;
   };

   struct Frame
   {
      Image scene;
      Image height;
      Image cone;
      std::array< Image, 2 > seeds;
      Image sdf;
      std::array< Image, 2 > cascades;
      Image irradiance;
      Image irradianceDirX;
      Image irradianceDirY;
      std::array< VkDescriptorSet, 2 > distanceSets = {};
      VkDescriptorSet sdfSet = VK_NULL_HANDLE;
      std::array< VkDescriptorSet, 2 > cascadeSets = {};
      VkDescriptorSet resolveSet = VK_NULL_HANDLE;
      Buffer directLightBuffer = {};
      VkDescriptorSet directSet = VK_NULL_HANDLE;
   };

   static Image
   CreateImage(uint32_t width, uint32_t height, VkFormat format, VkImageUsageFlags usage);
   static void
   DestroyImage(Image& image);
   void
   CreateScenePipeline(const RenderData& renderData);
   [[nodiscard]] VkPipeline
   CreateComputePipeline(const char* shader, VkPipelineLayout layout, VkPipelineCache pipelineCache,
                         const VkSpecializationInfo* specializationInfo = nullptr) const;
   [[nodiscard]] VkDescriptorSet
   CreateSet(const Image& scene, const Image& input, const Image& output0, const Image& sdf,
             const Image& output1, const Image& output2, const Image& height, const Image& cone,
             VkSampler inputSampler) const;

   // Kept in sync with MAX_FRAMES_IN_FLIGHT (asserted in the implementation).
   std::array< Frame, 2 > frames_ = {};
   Image historyIrradiance_;
   glm::mat4 prevViewProj_ = glm::mat4(1.0f);
   float prevCoverageScale_ = 1.0f;
   glm::vec2 prevUvOffset_ = {};
   bool hasHistory_ = false;
   CascadeLayout layout_;
   uint32_t firstJump_ = 1;
   uint32_t finalSeed_ = 0;
   VkSampler sampler_ = VK_NULL_HANDLE;
   VkSampler linearSampler_ = VK_NULL_HANDLE;
   VkDescriptorSetLayout historySetLayout_ = VK_NULL_HANDLE;
   VkDescriptorSet historySet_ = VK_NULL_HANDLE;
   VkPipelineLayout sceneLayout_ = VK_NULL_HANDLE;
   VkPipeline scenePipeline_ = VK_NULL_HANDLE;
   VkDescriptorSetLayout computeSetLayout_ = VK_NULL_HANDLE;
   VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
   VkPipelineLayout computeLayout_ = VK_NULL_HANDLE;
   VkPipeline distancePipeline_ = VK_NULL_HANDLE;
   VkPipeline sdfPipeline_ = VK_NULL_HANDLE;
   std::array< VkPipeline, 4 > cascadePipelines_ = {};
   VkPipeline resolvePipeline_ = VK_NULL_HANDLE;
   VkDescriptorSetLayout directSetLayout_ = VK_NULL_HANDLE;
   VkPipelineLayout directLayout_ = VK_NULL_HANDLE;
   VkPipeline directPipeline_ = VK_NULL_HANDLE;
};

} // namespace looper::renderer
