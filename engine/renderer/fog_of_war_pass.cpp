#include "fog_of_war_pass.hpp"

#include "command.hpp"
#include "pipeline_builder.hpp"
#include "shader.hpp"
#include "texture.hpp"
#include "utils/assert.hpp"
#include "vulkan_common.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <vector>

namespace looper::renderer {
namespace {

constexpr VkFormat OCCLUDER_FORMAT = VK_FORMAT_R8_UNORM;
constexpr VkFormat FOG_FORMAT = VK_FORMAT_R8G8B8A8_UNORM;

struct FogOccluderPushConstants
{
   float wallOpacityThreshold = 0.75f;
   int32_t playerRenderIdx = -1;
   int32_t pad0 = 0;
   int32_t pad1 = 0;
};
static_assert(sizeof(FogOccluderPushConstants) == 16);

struct FogPolarPushConstants
{
   glm::ivec2 extent = {};
   glm::vec2 viewerPos = {};
   uint32_t rayCount = 4096U;
   float maxRayDist = 4096.0f;
   float pad0 = 0.0f;
   float pad1 = 0.0f;
};
static_assert(sizeof(FogPolarPushConstants) == 32);

struct FogVisPushConstants
{
   glm::ivec2 extent = {};
   glm::vec2 viewerPos = {};
   uint32_t rayCount = 4096U;
   float viewRadius = 0.0f;
   float wallRevealPx = 24.0f;
   float shadowSoftness = 0.35f;
};
static_assert(sizeof(FogVisPushConstants) == 32);

struct FogExplorePushConstants
{
   glm::mat4 viewProj = glm::mat4(1.0f);
   glm::ivec2 minTexel = {};
   glm::ivec2 maxTexel = {};
   glm::ivec2 exploredExtent = {};
   glm::vec2 worldOrigin = {};
   glm::vec2 worldSize = {1.0f, 1.0f};
   glm::vec2 pad = {};
};
static_assert(sizeof(FogExplorePushConstants) == 112);

static_assert(MAX_FRAMES_IN_FLIGHT == 2);

} // namespace

FogOfWarPass::Image
FogOfWarPass::CreateImage(uint32_t width, uint32_t height, VkFormat format,
                          VkImageUsageFlags usage)
{
   Image result;
   const VkImageCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .pNext = {},
      .flags = {},
      .imageType = VK_IMAGE_TYPE_2D,
      .format = format,
      .extent = {.width = width, .height = height, .depth = 1},
      .mipLevels = 1,
      .arrayLayers = 1,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = usage | VK_IMAGE_USAGE_SAMPLED_BIT,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
      .queueFamilyIndexCount = {},
      .pQueueFamilyIndices = {},
      .initialLayout = {},
   };
   VmaAllocationCreateInfo allocationInfo = {};
   allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
   vk_check_error(vmaCreateImage(Data::vk_hAllocator, &info, &allocationInfo, &result.image,
                                 &result.allocation, nullptr),
                  "Failed to create fog of war image");
   result.view = Texture::CreateImageView(result.image, format, VK_IMAGE_ASPECT_COLOR_BIT, 1);
   return result;
}

void
FogOfWarPass::DestroyImage(Image& image)
{
   vkDestroyImageView(Data::vk_device, image.view, nullptr);
   if (image.image != VK_NULL_HANDLE)
   {
      vmaDestroyImage(Data::vk_hAllocator, image.image, image.allocation);
   }
   image = {};
}

void
FogOfWarPass::CreateOccluderPipeline(const RenderData& renderData)
{
   const VkPushConstantRange pushRange = {
      .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
      .offset = 0,
      .size = sizeof(FogOccluderPushConstants),
   };
   VkPipelineLayoutCreateInfo layoutInfo = {};
   layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   layoutInfo.setLayoutCount = 1;
   layoutInfo.pSetLayouts = &renderData.descriptorSetLayout;
   layoutInfo.pushConstantRangeCount = 1;
   layoutInfo.pPushConstantRanges = &pushRange;
   vk_check_error(vkCreatePipelineLayout(Data::vk_device, &layoutInfo, nullptr, &occluderLayout_),
                  "Failed to create fog occluder pipeline layout");

   const auto binding = Vertex::getBindingDescription();
   const auto attributes = Vertex::getAttributeDescriptions();
   occluderPipeline_ = GraphicsPipelineBuilder()
                          .SetShaders("fog_occluder.vert.spv", "fog_occluder.frag.spv")
                          .SetVertexInput(binding, attributes)
                          .SetTopology(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
                          .SetRasterizer(VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE)
                          .SetMultisampling(VK_SAMPLE_COUNT_1_BIT)
                          .SetBlendDisabled()
                          .SetColorFormat(OCCLUDER_FORMAT)
                          .SetLayout(occluderLayout_)
                          .Build(Data::vk_device, renderData.pipelineCache);
}

VkPipeline
FogOfWarPass::CreateComputePipeline(const char* shader, VkPipelineLayout layout,
                                    VkPipelineCache pipelineCache) const
{
   auto* const module = VulkanShader::CreateShaderModule(Data::vk_device, shader);
   const VkComputePipelineCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .pNext = {},
      .flags = {},
      .stage =
         {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .pNext = {},
            .flags = {},
            .stage = VK_SHADER_STAGE_COMPUTE_BIT,
            .module = module,
            .pName = "main",
            .pSpecializationInfo = nullptr,
         },
      .layout = layout,
      .basePipelineHandle = {},
      .basePipelineIndex = {},
   };
   VkPipeline result = VK_NULL_HANDLE;
   const auto status =
      vkCreateComputePipelines(Data::vk_device, pipelineCache, 1, &info, nullptr, &result);
   vkDestroyShaderModule(Data::vk_device, module, nullptr);
   vk_check_error(status, "Failed to create fog of war compute pipeline");
   return result;
}

void
FogOfWarPass::Create(const RenderData& renderData)
{
   const uint32_t rawW = std::max(renderData.swapChainExtent.width, 1U);
   const uint32_t rawH = std::max(renderData.swapChainExtent.height, 1U);
   const uint32_t longest = std::max(rawW, rawH);
   const double scale =
      std::min(1.0, static_cast< double >(MAX_VIEWPORT_RESOLUTION) / static_cast< double >(longest));
   width_ = std::max(1U, static_cast< uint32_t >(std::lround(static_cast< double >(rawW) * scale)));
   height_ =
      std::max(1U, static_cast< uint32_t >(std::lround(static_cast< double >(rawH) * scale)));

   VkSamplerCreateInfo samplerInfo = {};
   samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
   samplerInfo.magFilter = VK_FILTER_NEAREST;
   samplerInfo.minFilter = VK_FILTER_NEAREST;
   samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
   samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
   samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
   samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
   vk_check_error(vkCreateSampler(Data::vk_device, &samplerInfo, nullptr, &nearestSampler_),
                  "Failed to create fog nearest sampler");

   samplerInfo.magFilter = VK_FILTER_LINEAR;
   samplerInfo.minFilter = VK_FILTER_LINEAR;
   vk_check_error(vkCreateSampler(Data::vk_device, &samplerInfo, nullptr, &linearSampler_),
                  "Failed to create fog linear sampler");

   CreateOccluderPipeline(renderData);

   // Polar raymarch layout: binding 0 = occluder sampler, binding 1 = polarDepth SSBO.
   const std::array< VkDescriptorSetLayoutBinding, 2 > polarBindings = {{
      {
         .binding = 0,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
         .pImmutableSamplers = nullptr,
      },
      {
         .binding = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
         .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
         .pImmutableSamplers = nullptr,
      },
   }};
   VkDescriptorSetLayoutCreateInfo polarDescInfo = {};
   polarDescInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
   polarDescInfo.bindingCount = static_cast< uint32_t >(polarBindings.size());
   polarDescInfo.pBindings = polarBindings.data();
   vk_check_error(vkCreateDescriptorSetLayout(Data::vk_device, &polarDescInfo, nullptr,
                                              &polarSetLayout_),
                  "Failed to create fog polar descriptor layout");
   const VkPushConstantRange polarPushRange = {
      .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
      .offset = 0,
      .size = sizeof(FogPolarPushConstants),
   };
   VkPipelineLayoutCreateInfo polarLayoutInfo = {};
   polarLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   polarLayoutInfo.setLayoutCount = 1;
   polarLayoutInfo.pSetLayouts = &polarSetLayout_;
   polarLayoutInfo.pushConstantRangeCount = 1;
   polarLayoutInfo.pPushConstantRanges = &polarPushRange;
   vk_check_error(vkCreatePipelineLayout(Data::vk_device, &polarLayoutInfo, nullptr, &polarLayout_),
                  "Failed to create fog polar pipeline layout");
   polarPipeline_ = CreateComputePipeline("fog_polar.comp.spv", polarLayout_, renderData.pipelineCache);

   // Visibility resolve layout: binding 0 = occluder, binding 1 = polarDepth SSBO, binding 2 = visibility image.
   const std::array< VkDescriptorSetLayoutBinding, 3 > visBindings = {{
      {
         .binding = 0,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
         .pImmutableSamplers = nullptr,
      },
      {
         .binding = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
         .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
         .pImmutableSamplers = nullptr,
      },
      {
         .binding = 2,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
         .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
         .pImmutableSamplers = nullptr,
      },
   }};
   VkDescriptorSetLayoutCreateInfo visDescInfo = {};
   visDescInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
   visDescInfo.bindingCount = static_cast< uint32_t >(visBindings.size());
   visDescInfo.pBindings = visBindings.data();
   vk_check_error(vkCreateDescriptorSetLayout(Data::vk_device, &visDescInfo, nullptr, &visSetLayout_),
                  "Failed to create fog visibility descriptor layout");
   const VkPushConstantRange visPushRange = {
      .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
      .offset = 0,
      .size = sizeof(FogVisPushConstants),
   };
   VkPipelineLayoutCreateInfo visLayoutInfo = {};
   visLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   visLayoutInfo.setLayoutCount = 1;
   visLayoutInfo.pSetLayouts = &visSetLayout_;
   visLayoutInfo.pushConstantRangeCount = 1;
   visLayoutInfo.pPushConstantRanges = &visPushRange;
   vk_check_error(vkCreatePipelineLayout(Data::vk_device, &visLayoutInfo, nullptr, &visLayout_),
                  "Failed to create fog visibility pipeline layout");
   visPipeline_ = CreateComputePipeline("fog_of_war.comp.spv", visLayout_, renderData.pipelineCache);

   // Exploration memory update layout: binding 0 = visibility sampler, binding 1 = exploredMap storage image.
   const std::array< VkDescriptorSetLayoutBinding, 2 > exploreBindings = {{
      {
         .binding = 0,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
         .pImmutableSamplers = nullptr,
      },
      {
         .binding = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
         .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
         .pImmutableSamplers = nullptr,
      },
   }};
   VkDescriptorSetLayoutCreateInfo exploreDescInfo = {};
   exploreDescInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
   exploreDescInfo.bindingCount = static_cast< uint32_t >(exploreBindings.size());
   exploreDescInfo.pBindings = exploreBindings.data();
   vk_check_error(vkCreateDescriptorSetLayout(Data::vk_device, &exploreDescInfo, nullptr,
                                              &exploreSetLayout_),
                  "Failed to create fog explore descriptor layout");
   const VkPushConstantRange explorePushRange = {
      .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
      .offset = 0,
      .size = sizeof(FogExplorePushConstants),
   };
   VkPipelineLayoutCreateInfo exploreLayoutInfo = {};
   exploreLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   exploreLayoutInfo.setLayoutCount = 1;
   exploreLayoutInfo.pSetLayouts = &exploreSetLayout_;
   exploreLayoutInfo.pushConstantRangeCount = 1;
   exploreLayoutInfo.pPushConstantRanges = &explorePushRange;
   vk_check_error(
      vkCreatePipelineLayout(Data::vk_device, &exploreLayoutInfo, nullptr, &exploreLayout_),
      "Failed to create fog explore pipeline layout");
   explorePipeline_ =
      CreateComputePipeline("fog_explore.comp.spv", exploreLayout_, renderData.pipelineCache);

   const std::array< VkDescriptorPoolSize, 3 > poolSizes = {{
      {.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
       .descriptorCount = MAX_FRAMES_IN_FLIGHT * 3},
      {.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = MAX_FRAMES_IN_FLIGHT * 2},
      {.type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .descriptorCount = MAX_FRAMES_IN_FLIGHT * 2},
   }};
   VkDescriptorPoolCreateInfo poolInfo = {};
   poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
   poolInfo.maxSets = MAX_FRAMES_IN_FLIGHT * 3;
   poolInfo.poolSizeCount = static_cast< uint32_t >(poolSizes.size());
   poolInfo.pPoolSizes = poolSizes.data();
   vk_check_error(vkCreateDescriptorPool(Data::vk_device, &poolInfo, nullptr, &descriptorPool_),
                  "Failed to create fog of war descriptor pool");

   exploredMap_ = CreateImage(
      EXPLORED_EXTENT, EXPLORED_EXTENT, FOG_FORMAT,
      VkImageUsageFlags{VK_IMAGE_USAGE_STORAGE_BIT} | VK_IMAGE_USAGE_TRANSFER_DST_BIT
         | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);

   auto* const cmd = Command::BeginSingleTimeCommands();
   Command::TransitionImage(cmd, exploredMap_.image, VK_IMAGE_LAYOUT_UNDEFINED,
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE,
                            VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_CLEAR_BIT,
                            VK_ACCESS_2_TRANSFER_WRITE_BIT);
   const VkClearColorValue black = {{0.0f, 0.0f, 0.0f, 1.0f}};
   const VkImageSubresourceRange colorRange = {
      .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
      .baseMipLevel = 0,
      .levelCount = 1,
      .baseArrayLayer = 0,
      .layerCount = 1,
   };
   vkCmdClearColorImage(cmd, exploredMap_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1,
                        &colorRange);

   std::vector< VkImageMemoryBarrier2 > initBarriers;
   initBarriers.reserve(1U + (frames_.size() * 2U));
   initBarriers.push_back(Command::MakeImageBarrier(
      exploredMap_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_CLEAR_BIT,
      VK_ACCESS_2_TRANSFER_WRITE_BIT,
      VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
      VK_ACCESS_2_SHADER_SAMPLED_READ_BIT));

   for (auto& frame : frames_)
   {
      frame.occluder = CreateImage(width_, height_, OCCLUDER_FORMAT,
                                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
      frame.visibility = CreateImage(
         width_, height_, FOG_FORMAT,
         VkImageUsageFlags{VK_IMAGE_USAGE_STORAGE_BIT} | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
      frame.polarDepth = Buffer::CreateBuffer(POLAR_RAYS * sizeof(float),
                                              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                              VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

      initBarriers.push_back(Command::MakeImageBarrier(
         frame.occluder.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
         VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
         VK_ACCESS_2_SHADER_SAMPLED_READ_BIT));
      initBarriers.push_back(Command::MakeImageBarrier(
         frame.visibility.image, VK_IMAGE_LAYOUT_UNDEFINED,
         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
         VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
         VK_ACCESS_2_SHADER_SAMPLED_READ_BIT));

      // Allocate descriptor sets.
      const auto allocSet = [this](VkDescriptorSetLayout layout) {
         VkDescriptorSetAllocateInfo alloc = {};
         alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
         alloc.descriptorPool = descriptorPool_;
         alloc.descriptorSetCount = 1;
         alloc.pSetLayouts = &layout;
         VkDescriptorSet set = VK_NULL_HANDLE;
         vk_check_error(vkAllocateDescriptorSets(Data::vk_device, &alloc, &set),
                        "Failed to allocate fog of war descriptor set");
         return set;
      };
      frame.polarSet = allocSet(polarSetLayout_);
      frame.visSet = allocSet(visSetLayout_);
      frame.exploreSet = allocSet(exploreSetLayout_);

      const VkDescriptorImageInfo occluderInfo = {
         .sampler = nearestSampler_,
         .imageView = frame.occluder.view,
         .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
      };
      const VkDescriptorBufferInfo polarBufInfo = {
         .buffer = frame.polarDepth.buffer_,
         .offset = 0,
         .range = POLAR_RAYS * sizeof(float),
      };
      const VkDescriptorImageInfo visStorageInfo = {
         .sampler = VK_NULL_HANDLE,
         .imageView = frame.visibility.view,
         .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
      };
      const VkDescriptorImageInfo visSampledInfo = {
         .sampler = linearSampler_,
         .imageView = frame.visibility.view,
         .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
      };
      const VkDescriptorImageInfo exploredStorageInfo = {
         .sampler = VK_NULL_HANDLE,
         .imageView = exploredMap_.view,
         .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
      };

      const std::array< VkWriteDescriptorSet, 7 > writes = {{
         {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .pNext = nullptr,
          .dstSet = frame.polarSet,
          .dstBinding = 0,
          .dstArrayElement = 0,
          .descriptorCount = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
          .pImageInfo = &occluderInfo,
          .pBufferInfo = nullptr,
          .pTexelBufferView = nullptr},
         {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .pNext = nullptr,
          .dstSet = frame.polarSet,
          .dstBinding = 1,
          .dstArrayElement = 0,
          .descriptorCount = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
          .pImageInfo = nullptr,
          .pBufferInfo = &polarBufInfo,
          .pTexelBufferView = nullptr},
         {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .pNext = nullptr,
          .dstSet = frame.visSet,
          .dstBinding = 0,
          .dstArrayElement = 0,
          .descriptorCount = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
          .pImageInfo = &occluderInfo,
          .pBufferInfo = nullptr,
          .pTexelBufferView = nullptr},
         {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .pNext = nullptr,
          .dstSet = frame.visSet,
          .dstBinding = 1,
          .dstArrayElement = 0,
          .descriptorCount = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
          .pImageInfo = nullptr,
          .pBufferInfo = &polarBufInfo,
          .pTexelBufferView = nullptr},
         {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .pNext = nullptr,
          .dstSet = frame.visSet,
          .dstBinding = 2,
          .dstArrayElement = 0,
          .descriptorCount = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
          .pImageInfo = &visStorageInfo,
          .pBufferInfo = nullptr,
          .pTexelBufferView = nullptr},
         {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .pNext = nullptr,
          .dstSet = frame.exploreSet,
          .dstBinding = 0,
          .dstArrayElement = 0,
          .descriptorCount = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
          .pImageInfo = &visSampledInfo,
          .pBufferInfo = nullptr,
          .pTexelBufferView = nullptr},
         {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .pNext = nullptr,
          .dstSet = frame.exploreSet,
          .dstBinding = 1,
          .dstArrayElement = 0,
          .descriptorCount = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
          .pImageInfo = &exploredStorageInfo,
          .pBufferInfo = nullptr,
          .pTexelBufferView = nullptr},
      }};
      vkUpdateDescriptorSets(Data::vk_device, static_cast< uint32_t >(writes.size()), writes.data(),
                             0, nullptr);
   }

   Command::PipelineBarrier(cmd, initBarriers);
   Command::EndSingleTimeCommands(cmd);
   pendingResetExplored_ = false;
}

void
FogOfWarPass::ResetExplored()
{
   pendingResetExplored_ = true;
}

void
FogOfWarPass::Record(VkCommandBuffer commandBuffer, const RenderData& renderData,
                     uint32_t frameIndex, GpuProfiler* gpuProfiler)
{
   const auto fog = SanitizeFogOfWar(renderData.fogOfWar.settings);
   const bool fogActive = renderData.fogOfWar.active && fog.enabled;

   const VkImageSubresourceRange colorRange = {
      .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
      .baseMipLevel = 0,
      .levelCount = 1,
      .baseArrayLayer = 0,
      .layerCount = 1,
   };

   if (!fogActive)
   {
      if (pendingResetExplored_ && exploredMap_.image != VK_NULL_HANDLE)
      {
         Command::TransitionImage(
            commandBuffer, exploredMap_.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
         const VkClearColorValue black = {{0.0f, 0.0f, 0.0f, 1.0f}};
         vkCmdClearColorImage(commandBuffer, exploredMap_.image,
                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &colorRange);
         Command::TransitionImage(
            commandBuffer, exploredMap_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_CLEAR_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
         pendingResetExplored_ = false;
      }
      return;
   }

   const GpuProfiler::ScopedPass totalPass(gpuProfiler, commandBuffer, frameIndex, "Fog of War");
   const auto& frame = frames_.at(frameIndex);
   const auto viewProj = renderData.projMat * renderData.viewMat;
   const glm::vec2 extentF(static_cast< float >(width_), static_cast< float >(height_));

   // 1. Rasterize static tall wall/building occluders at 1x viewport resolution (player excluded).
   {
      const GpuProfiler::ScopedPass occPass(gpuProfiler, commandBuffer, frameIndex,
                                            "FoW: Occluder Mask");
      Command::TransitionImage(commandBuffer, frame.occluder.image, VK_IMAGE_LAYOUT_UNDEFINED,
                               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                               VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_NONE,
                               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

      VkRenderingAttachmentInfo colorAttachment = {};
      colorAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
      colorAttachment.imageView = frame.occluder.view;
      colorAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      colorAttachment.clearValue = {};

      VkRenderingInfo renderingInfo = {};
      renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
      renderingInfo.renderArea.extent = {.width = width_, .height = height_};
      renderingInfo.layerCount = 1;
      renderingInfo.colorAttachmentCount = 1;
      renderingInfo.pColorAttachments = &colorAttachment;

      vkCmdBeginRendering(commandBuffer, &renderingInfo);
      const VkViewport viewport = {
         .x = 0.0f,
         .y = 0.0f,
         .width = extentF.x,
         .height = extentF.y,
         .minDepth = 0.0f,
         .maxDepth = 1.0f,
      };
      const VkRect2D scissor = {
         .offset = {.x = 0, .y = 0},
         .extent = {.width = width_, .height = height_},
      };
      vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
      vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
      vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, occluderPipeline_);
      vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, occluderLayout_, 0, 1,
                              &renderData.descriptorSets.at(frameIndex), 0, nullptr);

      const FogOccluderPushConstants occPush = {
         .wallOpacityThreshold = fog.wallOpacityThreshold,
         .playerRenderIdx = renderData.fogOfWar.playerRenderIdx,
      };
      vkCmdPushConstants(commandBuffer, occluderLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
                         sizeof(occPush), &occPush);

      const VkDeviceSize offset = 0;
      for (const uint32_t layer : LAYER_DRAW_ORDER)
      {
         if (renderData.numMeshes.at(layer) == 0)
         {
            continue;
         }
         vkCmdBindVertexBuffers(commandBuffer, 0, 1, &renderData.vertexBuffer.at(layer).buffer_,
                                &offset);
         vkCmdBindIndexBuffer(commandBuffer, renderData.indexBuffer.at(layer).buffer_, 0,
                              VK_INDEX_TYPE_UINT32);
         vkCmdDrawIndexed(commandBuffer, renderData.numMeshes.at(layer) * INDICES_PER_SPRITE, 1, 0,
                          0, 0);
      }
      vkCmdEndRendering(commandBuffer);

      Command::TransitionImage(commandBuffer, frame.occluder.image,
                               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                               VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
   }

   const glm::vec4 clip = viewProj * glm::vec4(renderData.fogOfWar.viewerPos, 0.0f, 1.0f);
   const float safeW = std::abs(clip.w) > 1e-6f ? clip.w : 1.0f;
   const glm::vec2 ndc = glm::vec2(clip.x, clip.y) / safeW;
   const glm::vec2 viewerPixelPos = ((ndc * 0.5f) + 0.5f) * extentF;

   const glm::vec4 clipStepX = viewProj * glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
   const float pixelsPerWorldUnit =
      glm::length((glm::vec2(clipStepX.x, clipStepX.y) / std::abs(safeW)) * 0.5f * extentF);
   const float maxViewportDiag = (glm::length(extentF) * 2.0f) + 64.0f;

   // 2. Trace 4096 360-degree rays from the player center through the 1x viewport occluder mask.
   {
      const GpuProfiler::ScopedPass polarPass(gpuProfiler, commandBuffer, frameIndex,
                                              "FoW: Polar Raymarch");
      const FogPolarPushConstants polarPush = {
         .extent = {static_cast< int32_t >(width_), static_cast< int32_t >(height_)},
         .viewerPos = viewerPixelPos,
         .rayCount = POLAR_RAYS,
         .maxRayDist = maxViewportDiag,
      };
      vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, polarPipeline_);
      vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, polarLayout_, 0, 1,
                              &frame.polarSet, 0, nullptr);
      vkCmdPushConstants(commandBuffer, polarLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                         sizeof(polarPush), &polarPush);
      vkCmdDispatch(commandBuffer, POLAR_RAYS / 64U, 1, 1);
   }

   // Synchronize polar depth SSBO write -> read and transition visibility output to GENERAL.
   {
      const VkBufferMemoryBarrier2 polarBufBarrier = {
         .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
         .pNext = nullptr,
         .srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
         .srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
         .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
         .dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
         .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .buffer = frame.polarDepth.buffer_,
         .offset = 0,
         .size = VK_WHOLE_SIZE,
      };
      const VkImageMemoryBarrier2 visPreBarrier = Command::MakeImageBarrier(
         frame.visibility.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
         VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
         VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
         VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
      const VkDependencyInfo depInfo = {
         .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
         .pNext = nullptr,
         .dependencyFlags = 0,
         .memoryBarrierCount = 0,
         .pMemoryBarriers = nullptr,
         .bufferMemoryBarrierCount = 1,
         .pBufferMemoryBarriers = &polarBufBarrier,
         .imageMemoryBarrierCount = 1,
         .pImageMemoryBarriers = &visPreBarrier,
      };
      vkCmdPipelineBarrier2(commandBuffer, &depInfo);
   }

   // 3. Resolve crisp 1x viewport visibility mask with wall-only front-face reveal & angular PCF.
   {
      const GpuProfiler::ScopedPass visPass(gpuProfiler, commandBuffer, frameIndex,
                                            "FoW: Visibility Resolve");
      const FogVisPushConstants visPush = {
         .extent = {static_cast< int32_t >(width_), static_cast< int32_t >(height_)},
         .viewerPos = viewerPixelPos,
         .rayCount = POLAR_RAYS,
         .viewRadius = fog.viewDistance > 1.0f ? (fog.viewDistance * pixelsPerWorldUnit) : 0.0f,
         .wallRevealPx = fog.wallRevealDepth * pixelsPerWorldUnit,
         .shadowSoftness = fog.shadowSoftness,
      };
      vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, visPipeline_);
      vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, visLayout_, 0, 1,
                              &frame.visSet, 0, nullptr);
      vkCmdPushConstants(commandBuffer, visLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(visPush),
                         &visPush);
      vkCmdDispatch(commandBuffer, (width_ + 7U) / 8U, (height_ + 7U) / 8U, 1);

      Command::TransitionImage(commandBuffer, frame.visibility.image, VK_IMAGE_LAYOUT_GENERAL,
                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                               VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                               VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                               VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT
                                  | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
   }

   // 4. Accumulate seen areas into persistent world-space exploration memory.
   if (pendingResetExplored_)
   {
      Command::TransitionImage(
         commandBuffer, exploredMap_.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
         VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
         VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
      const VkClearColorValue black = {{0.0f, 0.0f, 0.0f, 1.0f}};
      vkCmdClearColorImage(commandBuffer, exploredMap_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           &black, 1, &colorRange);
      if (fog.exploreMemory)
      {
         Command::TransitionImage(
            commandBuffer, exploredMap_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            VkAccessFlags2{VK_ACCESS_2_SHADER_STORAGE_READ_BIT}
               | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
      }
      else
      {
         Command::TransitionImage(
            commandBuffer, exploredMap_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_CLEAR_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
      }
      pendingResetExplored_ = false;
   }
   else if (fog.exploreMemory)
   {
      Command::TransitionImage(
         commandBuffer, exploredMap_.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
         VK_IMAGE_LAYOUT_GENERAL,
         VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
         VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
         VkAccessFlags2{VK_ACCESS_2_SHADER_STORAGE_READ_BIT}
            | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
   }

   if (fog.exploreMemory)
   {
      const GpuProfiler::ScopedPass explorePass(gpuProfiler, commandBuffer, frameIndex,
                                                "FoW: Exploration Memory");
      const glm::vec2 worldOrigin(renderData.fogOfWar.worldBounds.x,
                                  renderData.fogOfWar.worldBounds.y);
      const glm::vec2 worldSize(std::max(renderData.fogOfWar.worldBounds.z, 1e-4f),
                                std::max(renderData.fogOfWar.worldBounds.w, 1e-4f));

      const glm::mat4 invViewProj = glm::inverse(viewProj);
      constexpr std::array< glm::vec2, 4 > ndcCorners = {{
         {-1.0f, -1.0f},
         {1.0f, -1.0f},
         {1.0f, 1.0f},
         {-1.0f, 1.0f},
      }};

      glm::vec2 minWorld(1e30f);
      glm::vec2 maxWorld(-1e30f);
      for (const auto& corner : ndcCorners)
      {
         const glm::vec4 w = invViewProj * glm::vec4(corner, 0.0f, 1.0f);
         const float wDiv = std::abs(w.w) > 1e-6f ? w.w : 1.0f;
         const glm::vec2 pt = glm::vec2(w.x, w.y) / wDiv;
         minWorld = glm::min(minWorld, pt);
         maxWorld = glm::max(maxWorld, pt);
      }

      const auto exploredF = static_cast< float >(EXPLORED_EXTENT);
      const int32_t maxIdx = static_cast< int32_t >(EXPLORED_EXTENT) - 1;
      const glm::vec2 minUV = (minWorld - worldOrigin) / worldSize;
      const glm::vec2 maxUV = (maxWorld - worldOrigin) / worldSize;
      const glm::ivec2 minTexel(
         std::clamp(static_cast< int32_t >(std::floor(minUV.x * exploredF)) - 1, 0, maxIdx),
         std::clamp(static_cast< int32_t >(std::floor(minUV.y * exploredF)) - 1, 0, maxIdx));
      const glm::ivec2 maxTexel(
         std::clamp(static_cast< int32_t >(std::ceil(maxUV.x * exploredF)) + 1, 0, maxIdx),
         std::clamp(static_cast< int32_t >(std::ceil(maxUV.y * exploredF)) + 1, 0, maxIdx));

      if (minTexel.x <= maxTexel.x && minTexel.y <= maxTexel.y)
      {
         const auto dispatchW = static_cast< uint32_t >(maxTexel.x - minTexel.x + 1);
         const auto dispatchH = static_cast< uint32_t >(maxTexel.y - minTexel.y + 1);
         const FogExplorePushConstants explorePush = {
            .viewProj = viewProj,
            .minTexel = minTexel,
            .maxTexel = maxTexel,
            .exploredExtent = {static_cast< int32_t >(EXPLORED_EXTENT),
                               static_cast< int32_t >(EXPLORED_EXTENT)},
            .worldOrigin = worldOrigin,
            .worldSize = worldSize,
         };
         vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, explorePipeline_);
         vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, exploreLayout_, 0,
                                 1, &frame.exploreSet, 0, nullptr);
         vkCmdPushConstants(commandBuffer, exploreLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                            sizeof(explorePush), &explorePush);
         vkCmdDispatch(commandBuffer, (dispatchW + 7U) / 8U, (dispatchH + 7U) / 8U, 1);
      }

      Command::TransitionImage(commandBuffer, exploredMap_.image, VK_IMAGE_LAYOUT_GENERAL,
                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                               VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                               VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
   }
}

VkDescriptorImageInfo
FogOfWarPass::GetVisibility(uint32_t frame) const
{
   return {
      .sampler = linearSampler_,
      .imageView = frames_.at(frame).visibility.view,
      .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
   };
}

VkDescriptorImageInfo
FogOfWarPass::GetExplored() const
{
   return {
      .sampler = linearSampler_,
      .imageView = exploredMap_.view,
      .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
   };
}

VkImage
FogOfWarPass::GetVisibilityImage(uint32_t frame) const
{
   return frames_.at(frame).visibility.image;
}

VkImage
FogOfWarPass::GetExploredImage() const
{
   return exploredMap_.image;
}

void
FogOfWarPass::Destroy()
{
   vkDestroyDescriptorPool(Data::vk_device, descriptorPool_, nullptr);
   DestroyImage(exploredMap_);
   for (auto& frame : frames_)
   {
      DestroyImage(frame.occluder);
      DestroyImage(frame.visibility);
      frame.polarDepth.Destroy();
   }
   for (auto* const pipeline : {occluderPipeline_, polarPipeline_, visPipeline_, explorePipeline_})
   {
      vkDestroyPipeline(Data::vk_device, pipeline, nullptr);
   }
   vkDestroyPipelineLayout(Data::vk_device, occluderLayout_, nullptr);
   vkDestroyPipelineLayout(Data::vk_device, polarLayout_, nullptr);
   vkDestroyPipelineLayout(Data::vk_device, visLayout_, nullptr);
   vkDestroyPipelineLayout(Data::vk_device, exploreLayout_, nullptr);
   vkDestroyDescriptorSetLayout(Data::vk_device, polarSetLayout_, nullptr);
   vkDestroyDescriptorSetLayout(Data::vk_device, visSetLayout_, nullptr);
   vkDestroyDescriptorSetLayout(Data::vk_device, exploreSetLayout_, nullptr);
   vkDestroySampler(Data::vk_device, nearestSampler_, nullptr);
   vkDestroySampler(Data::vk_device, linearSampler_, nullptr);
   *this = {};
}

} // namespace looper::renderer
