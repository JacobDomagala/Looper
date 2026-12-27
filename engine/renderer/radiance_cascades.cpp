#include "radiance_cascades.hpp"
#include "core/config.hpp"

#include "command.hpp"
#include "pipeline_builder.hpp"
#include "shader.hpp"
#include "texture.hpp"
#include "vulkan_common.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iterator>
#include <vector>

namespace looper::renderer {
namespace {
constexpr VkFormat RADIANCE_FORMAT = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkFormat HEIGHT_FORMAT = VK_FORMAT_R8_UNORM;
constexpr VkFormat SEED_FORMAT = VK_FORMAT_R16G16B16A16_UINT;
constexpr VkFormat SDF_FORMAT = VK_FORMAT_R16G16_SFLOAT;
constexpr uint32_t MAX_DIRECT_LIGHTS = 128U;

struct CascadePushConstants
{
   glm::ivec2 extent;
   int32_t cascade = 0;
   int32_t cascadeCount = 0;
   int32_t jump = 0;
   int32_t padding = 0; // Keep gridOrigin at the GLSL push-constant offset of 24 bytes.
   alignas(8) glm::ivec2 gridOrigin;
};
static_assert(sizeof(CascadePushConstants) == 32);
static_assert(offsetof(CascadePushConstants, gridOrigin) == 24);
static_assert(MAX_FRAMES_IN_FLIGHT == 2);

struct DirectLightPushConstants
{
   glm::ivec2 extent = {};
   int32_t lightCount = 0;
   int32_t padding = 0;
};
static_assert(sizeof(DirectLightPushConstants) == 16);

struct DirectLightCaptureGPU
{
   glm::vec4 posRadiusElev = {};
   glm::vec4 colorFlags = {};
   glm::vec4 coneDirCos = {};
};
static_assert(sizeof(DirectLightCaptureGPU) == 48);

struct DirectLightBufferGPU
{
   uint32_t count = 0;
   uint32_t pad0 = 0;
   uint32_t pad1 = 0;
   uint32_t pad2 = 0;
   std::array< DirectLightCaptureGPU, MAX_DIRECT_LIGHTS > lights = {};
};
static_assert(sizeof(DirectLightBufferGPU) == 16 + (MAX_DIRECT_LIGHTS * 48));

struct SceneCapturePushConstants
{
   glm::mat4 prevViewProj = glm::mat4(1.0f);
   glm::vec4 prevCapture = {1.0f, 0.0f, 0.0f, 0.0f}; // coverageScale, uvOffset.xy, bounce
   glm::vec4 lightingExtent = {1.0f, 1.0f, 0.0f, 0.0f};
};
static_assert(sizeof(SceneCapturePushConstants) == 96);
} // namespace

RadianceCascades::Image
RadianceCascades::CreateImage(uint32_t width, uint32_t height, VkFormat format,
                              VkImageUsageFlags usage)
{
   Image result;
   VkImageCreateInfo const info = {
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
                  "Failed to create a radiance cascades image");
   result.view = Texture::CreateImageView(result.image, format, VK_IMAGE_ASPECT_COLOR_BIT, 1);
   return result;
}

void
RadianceCascades::DestroyImage(Image& image)
{
   vkDestroyImageView(Data::vk_device, image.view, nullptr);
   if (image.image != VK_NULL_HANDLE)
   {
      vmaDestroyImage(Data::vk_hAllocator, image.image, image.allocation);
   }
   image = {};
}

void
RadianceCascades::CreateScenePipeline(const RenderData& renderData)
{
   const VkDescriptorSetLayoutBinding historyBinding = {
      .binding = 0,
      .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
      .descriptorCount = 1,
      .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
      .pImmutableSamplers = nullptr,
   };
   VkDescriptorSetLayoutCreateInfo historyLayoutInfo = {};
   historyLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
   historyLayoutInfo.bindingCount = 1;
   historyLayoutInfo.pBindings = &historyBinding;
   vk_check_error(vkCreateDescriptorSetLayout(Data::vk_device, &historyLayoutInfo, nullptr,
                                              &historySetLayout_),
                  "Failed to create lighting history descriptor layout");

   const std::array< VkDescriptorSetLayout, 2 > setLayouts = {
      renderData.descriptorSetLayout,
      historySetLayout_,
   };
   const VkPushConstantRange pushRange = {
      .stageFlags = VkShaderStageFlags{VK_SHADER_STAGE_VERTEX_BIT} | VK_SHADER_STAGE_FRAGMENT_BIT,
      .offset = 0,
      .size = sizeof(SceneCapturePushConstants),
   };
   VkPipelineLayoutCreateInfo layoutInfo = {};
   layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   layoutInfo.setLayoutCount = static_cast< uint32_t >(setLayouts.size());
   layoutInfo.pSetLayouts = setLayouts.data();
   layoutInfo.pushConstantRangeCount = 1;
   layoutInfo.pPushConstantRanges = &pushRange;
   vk_check_error(vkCreatePipelineLayout(Data::vk_device, &layoutInfo, nullptr, &sceneLayout_),
                  "Failed to create lighting scene pipeline layout");

   const auto binding = Vertex::getBindingDescription();
   const auto attributes = Vertex::getAttributeDescriptions();

   const VkPipelineColorBlendAttachmentState heightBlend = {
      .blendEnable = VK_TRUE,
      .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
      .dstColorBlendFactor = VK_BLEND_FACTOR_ONE,
      .colorBlendOp = VK_BLEND_OP_MAX,
      .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
      .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
      .alphaBlendOp = VK_BLEND_OP_MAX,
      .colorWriteMask = VK_COLOR_COMPONENT_R_BIT,
   };

   const VkPipelineColorBlendAttachmentState coneBlend = {
      .blendEnable = VK_TRUE,
      .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
      .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
      .colorBlendOp = VK_BLEND_OP_ADD,
      .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
      .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
      .alphaBlendOp = VK_BLEND_OP_ADD,
      .colorWriteMask = VkColorComponentFlags{VK_COLOR_COMPONENT_R_BIT}
                        | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT
                        | VK_COLOR_COMPONENT_A_BIT,
   };

   scenePipeline_ =
      GraphicsPipelineBuilder()
         .SetShaders("radiance_scene.vert.spv", "radiance_scene.frag.spv")
         .SetVertexInput(binding, attributes)
         .SetTopology(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
         .SetRasterizer(VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE)
         .SetMultisampling(VK_SAMPLE_COUNT_1_BIT)
         .SetAlphaBlend(VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                        VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA)
         .SetColorFormat(RADIANCE_FORMAT)
         .AddColorAttachment(HEIGHT_FORMAT, heightBlend)
         .AddColorAttachment(RADIANCE_FORMAT, coneBlend)
         .SetLayout(sceneLayout_)
         .Build(Data::vk_device, renderData.pipelineCache);
}

VkPipeline
RadianceCascades::CreateComputePipeline(const char* shader, VkPipelineLayout layout,
                                        VkPipelineCache pipelineCache,
                                        const VkSpecializationInfo* specializationInfo) const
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
            .pSpecializationInfo = specializationInfo,
         },
      .layout = layout,
      .basePipelineHandle = {},
      .basePipelineIndex = {},
   };
   VkPipeline result = VK_NULL_HANDLE;
   const auto status =
      vkCreateComputePipelines(Data::vk_device, pipelineCache, 1, &info, nullptr, &result);
   vkDestroyShaderModule(Data::vk_device, module, nullptr);
   vk_check_error(status, "Failed to create radiance cascades compute pipeline");
   return result;
}

VkDescriptorSet
RadianceCascades::CreateSet(const Image& scene, const Image& input, const Image& output0,
                            const Image& sdf, const Image& output1, const Image& output2,
                            const Image& height, const Image& cone, VkSampler inputSampler) const
{
   VkDescriptorSetAllocateInfo allocation = {};
   allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
   allocation.descriptorPool = descriptorPool_;
   allocation.descriptorSetCount = 1;
   allocation.pSetLayouts = &computeSetLayout_;
   VkDescriptorSet result = VK_NULL_HANDLE;
   vk_check_error(vkAllocateDescriptorSets(Data::vk_device, &allocation, &result),
                  "Failed to allocate radiance cascades descriptors");
   const std::array< VkDescriptorImageInfo, 8 > images = {
      {
         {
            .sampler = sampler_,
            .imageView = scene.view,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
         },
         {
            .sampler = inputSampler,
            .imageView = input.view,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
         },
         {
            .sampler = VK_NULL_HANDLE,
            .imageView = output0.view,
            .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
         },
         {
            .sampler = sampler_,
            .imageView = sdf.view,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
         },
         {
            .sampler = VK_NULL_HANDLE,
            .imageView = output1.view,
            .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
         },
         {
            .sampler = VK_NULL_HANDLE,
            .imageView = output2.view,
            .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
         },
         {
            .sampler = sampler_,
            .imageView = height.view,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
         },
         {
            .sampler = sampler_,
            .imageView = cone.view,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
         },
      },
   };
   std::array< VkWriteDescriptorSet, 8 > writes = {};
   for (uint32_t i = 0; i < writes.size(); ++i)
   {
      writes.at(i).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      writes.at(i).dstSet = result;
      writes.at(i).dstBinding = i;
      writes.at(i).descriptorCount = 1;
      writes.at(i).descriptorType = (i == 2 || i == 4 || i == 5)
                                       ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                                       : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      writes.at(i).pImageInfo = &images.at(i);
   }
   vkUpdateDescriptorSets(Data::vk_device, static_cast< uint32_t >(writes.size()), writes.data(), 0,
                          nullptr);
   return result;
}

void
RadianceCascades::Create(const RenderData& renderData)
{
   layout_ = GetCascadeLayout(renderData.swapChainExtent.width, renderData.swapChainExtent.height,
                              GetConfig().lighting.maxResolution);
   for (const auto format : {RADIANCE_FORMAT, HEIGHT_FORMAT, SEED_FORMAT, SDF_FORMAT})
   {
      VkFormatProperties properties = {};
      vkGetPhysicalDeviceFormatProperties(Data::vk_physicalDevice, format, &properties);
      VkFormatFeatureFlags required = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
      if (format == HEIGHT_FORMAT)
      {
         required |= VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT;
      }
      else
      {
         required |= VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;
      }
      if (format == RADIANCE_FORMAT)
      {
         required |= VkFormatFeatureFlags{VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT}
                     | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
      }
      utils::Assert((properties.optimalTilingFeatures & required) == required,
                    "GPU does not support radiance cascades image formats");
   }
   firstJump_ = 1;
   while (firstJump_ < std::max(layout_.width, layout_.height))
   {
      firstJump_ *= 2;
   }
   firstJump_ /= 2;
   finalSeed_ = 0;
   for (auto jump = firstJump_; jump > 0; jump /= 2)
   {
      finalSeed_ = 1u - finalSeed_;
   }
   // An additional unit jump (JFA+1) reduces distance-field errors near corners.
   finalSeed_ = 1u - finalSeed_;

   VkSamplerCreateInfo samplerInfo = {};
   samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
   samplerInfo.magFilter = VK_FILTER_NEAREST;
   samplerInfo.minFilter = VK_FILTER_NEAREST;
   samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
   samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
   samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
   samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
   vk_check_error(vkCreateSampler(Data::vk_device, &samplerInfo, nullptr, &sampler_),
                  "Failed to create lighting sampler");
   samplerInfo.magFilter = VK_FILTER_LINEAR;
   samplerInfo.minFilter = VK_FILTER_LINEAR;
   vk_check_error(vkCreateSampler(Data::vk_device, &samplerInfo, nullptr, &linearSampler_),
                  "Failed to create irradiance sampler");
   CreateScenePipeline(renderData);

   std::array< VkDescriptorSetLayoutBinding, 8 > bindings = {};
   for (uint32_t i = 0; i < bindings.size(); ++i)
   {
      bindings.at(i).binding = i;
      bindings.at(i).descriptorCount = 1;
      bindings.at(i).descriptorType = (i == 2 || i == 4 || i == 5)
                                         ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                                         : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      bindings.at(i).stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
   }
   VkDescriptorSetLayoutCreateInfo descriptorLayoutInfo = {};
   descriptorLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
   descriptorLayoutInfo.bindingCount = static_cast< uint32_t >(bindings.size());
   descriptorLayoutInfo.pBindings = bindings.data();
   vk_check_error(vkCreateDescriptorSetLayout(Data::vk_device, &descriptorLayoutInfo, nullptr,
                                              &computeSetLayout_),
                  "Failed to create radiance cascades descriptor layout");
   const VkPushConstantRange pushRange = {
      .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
      .offset = 0,
      .size = sizeof(CascadePushConstants),
   };
   VkPipelineLayoutCreateInfo pipelineLayoutInfo = {};
   pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   pipelineLayoutInfo.setLayoutCount = 1;
   pipelineLayoutInfo.pSetLayouts = &computeSetLayout_;
   pipelineLayoutInfo.pushConstantRangeCount = 1;
   pipelineLayoutInfo.pPushConstantRanges = &pushRange;
   vk_check_error(
      vkCreatePipelineLayout(Data::vk_device, &pipelineLayoutInfo, nullptr, &computeLayout_),
      "Failed to create radiance cascades pipeline layout");
   distancePipeline_ =
      CreateComputePipeline("radiance_distance.comp.spv", computeLayout_, renderData.pipelineCache);
   sdfPipeline_ =
      CreateComputePipeline("radiance_sdf.comp.spv", computeLayout_, renderData.pipelineCache);
   for (size_t idx = 0; idx < cascadePipelines_.size(); ++idx)
   {
      const auto mode = static_cast< int32_t >(idx);
      const VkSpecializationMapEntry entry = {
         .constantID = 0,
         .offset = 0,
         .size = sizeof(mode),
      };
      const VkSpecializationInfo specInfo = {
         .mapEntryCount = 1,
         .pMapEntries = &entry,
         .dataSize = sizeof(mode),
         .pData = &mode,
      };
      cascadePipelines_.at(idx) = CreateComputePipeline(
         "radiance_cascade.comp.spv", computeLayout_, renderData.pipelineCache, &specInfo);
   }
   resolvePipeline_ =
      CreateComputePipeline("radiance_resolve.comp.spv", computeLayout_, renderData.pipelineCache);

   std::array< VkDescriptorSetLayoutBinding, 7 > directBindings = {};
   for (uint32_t i = 0; i < directBindings.size(); ++i)
   {
      directBindings.at(i).binding = i;
      directBindings.at(i).descriptorCount = 1;
      if (i <= 2)
      {
         directBindings.at(i).descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      }
      else if (i <= 5)
      {
         directBindings.at(i).descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
      }
      else
      {
         directBindings.at(i).descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      }
      directBindings.at(i).stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
   }
   VkDescriptorSetLayoutCreateInfo directDescLayoutInfo = {};
   directDescLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
   directDescLayoutInfo.bindingCount = static_cast< uint32_t >(directBindings.size());
   directDescLayoutInfo.pBindings = directBindings.data();
   vk_check_error(vkCreateDescriptorSetLayout(Data::vk_device, &directDescLayoutInfo, nullptr,
                                              &directSetLayout_),
                  "Failed to create direct light descriptor layout");
   const VkPushConstantRange directPushRange = {
      .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
      .offset = 0,
      .size = sizeof(DirectLightPushConstants),
   };
   VkPipelineLayoutCreateInfo directLayoutInfo = {};
   directLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   directLayoutInfo.setLayoutCount = 1;
   directLayoutInfo.pSetLayouts = &directSetLayout_;
   directLayoutInfo.pushConstantRangeCount = 1;
   directLayoutInfo.pPushConstantRanges = &directPushRange;
   vk_check_error(
      vkCreatePipelineLayout(Data::vk_device, &directLayoutInfo, nullptr, &directLayout_),
      "Failed to create direct light pipeline layout");
   directPipeline_ =
      CreateComputePipeline("radiance_direct.comp.spv", directLayout_, renderData.pipelineCache);

   constexpr uint32_t computeSetCount = MAX_FRAMES_IN_FLIGHT * 6;
   constexpr uint32_t totalSetCount = computeSetCount + MAX_FRAMES_IN_FLIGHT + 1; // +direct +history
   const std::array< VkDescriptorPoolSize, 3 > sizes = {
      {
         {
            .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = (computeSetCount * 5) + (MAX_FRAMES_IN_FLIGHT * 3) + 1,
         },
         {
            .type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            .descriptorCount = (computeSetCount * 3) + (MAX_FRAMES_IN_FLIGHT * 3),
         },
         {
            .type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = MAX_FRAMES_IN_FLIGHT,
         },
      },
   };
   VkDescriptorPoolCreateInfo poolInfo = {};
   poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
   poolInfo.maxSets = totalSetCount;
   poolInfo.poolSizeCount = static_cast< uint32_t >(sizes.size());
   poolInfo.pPoolSizes = sizes.data();
   vk_check_error(vkCreateDescriptorPool(Data::vk_device, &poolInfo, nullptr, &descriptorPool_),
                  "Failed to create radiance cascades descriptor pool");

   historyIrradiance_ = CreateImage(layout_.width, layout_.height, RADIANCE_FORMAT,
                                    VK_IMAGE_USAGE_TRANSFER_DST_BIT);
   VkDescriptorSetAllocateInfo historyAlloc = {};
   historyAlloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
   historyAlloc.descriptorPool = descriptorPool_;
   historyAlloc.descriptorSetCount = 1;
   historyAlloc.pSetLayouts = &historySetLayout_;
   vk_check_error(vkAllocateDescriptorSets(Data::vk_device, &historyAlloc, &historySet_),
                  "Failed to allocate lighting history descriptor");
   const VkDescriptorImageInfo historyInfo = {
      .sampler = linearSampler_,
      .imageView = historyIrradiance_.view,
      .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
   };
   VkWriteDescriptorSet historyWrite = {};
   historyWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
   historyWrite.dstSet = historySet_;
   historyWrite.dstBinding = 0;
   historyWrite.descriptorCount = 1;
   historyWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   historyWrite.pImageInfo = &historyInfo;
   vkUpdateDescriptorSets(Data::vk_device, 1, &historyWrite, 0, nullptr);

   auto* const commandBuffer = Command::BeginSingleTimeCommands();
   Command::TransitionImage(commandBuffer, historyIrradiance_.image, VK_IMAGE_LAYOUT_UNDEFINED,
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE,
                            VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_CLEAR_BIT,
                            VK_ACCESS_2_TRANSFER_WRITE_BIT);
   const VkClearColorValue black = {{0.0f, 0.0f, 0.0f, 0.0f}};
   const VkImageSubresourceRange colorRange = {
      .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
      .baseMipLevel = 0,
      .levelCount = 1,
      .baseArrayLayer = 0,
      .layerCount = 1,
   };
   vkCmdClearColorImage(commandBuffer, historyIrradiance_.image,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &colorRange);

   std::vector< VkImageMemoryBarrier2 > initBarriers;
   initBarriers.reserve(1 + (frames_.size() * 11));
   initBarriers.push_back(Command::MakeImageBarrier(
      historyIrradiance_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_CLEAR_BIT,
      VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
      VK_ACCESS_2_SHADER_SAMPLED_READ_BIT));

   for (auto& frame : frames_)
   {
      frame.scene = CreateImage(layout_.width, layout_.height, RADIANCE_FORMAT,
                                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
      frame.height = CreateImage(layout_.width, layout_.height, HEIGHT_FORMAT,
                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
      frame.cone = CreateImage(layout_.width, layout_.height, RADIANCE_FORMAT,
                               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
      std::ranges::generate(frame.seeds, [this] {
         return CreateImage(layout_.width, layout_.height, SEED_FORMAT,
                            VK_IMAGE_USAGE_STORAGE_BIT);
      });
      frame.sdf =
         CreateImage(layout_.width, layout_.height, SDF_FORMAT, VK_IMAGE_USAGE_STORAGE_BIT);
      std::ranges::generate(frame.cascades, [this] {
         return CreateImage(layout_.atlasWidth, layout_.atlasHeight, RADIANCE_FORMAT,
                            VK_IMAGE_USAGE_STORAGE_BIT);
      });
      frame.irradiance = CreateImage(layout_.width, layout_.height, RADIANCE_FORMAT,
                                     VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
      frame.irradianceDirX = CreateImage(
         layout_.width, layout_.height, RADIANCE_FORMAT,
         VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
      frame.irradianceDirY = CreateImage(
         layout_.width, layout_.height, RADIANCE_FORMAT,
         VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
      const std::array< const Image*, 11 > frameImages = {
         &frame.scene,
         &frame.height,
         &frame.cone,
         frame.seeds.data(),
         &frame.seeds.at(1),
         &frame.sdf,
         frame.cascades.data(),
         &frame.cascades.at(1),
         &frame.irradiance,
         &frame.irradianceDirX,
         &frame.irradianceDirY,
      };
      std::ranges::transform(frameImages, std::back_inserter(initBarriers),
                             [](const Image* image) {
                                return Command::MakeImageBarrier(
                                   image->image, VK_IMAGE_LAYOUT_UNDEFINED,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT
                                      | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
                             });
      for (uint32_t i = 0; i < 2; ++i)
      {
         frame.distanceSets.at(i) =
            CreateSet(frame.scene, frame.seeds.at(1u - i), frame.seeds.at(i), frame.sdf,
                      frame.seeds.at(i), frame.seeds.at(i), frame.height, frame.cone, sampler_);
         frame.cascadeSets.at(i) = CreateSet(
            frame.scene, frame.cascades.at(1u - i), frame.cascades.at(i), frame.sdf,
            frame.cascades.at(i), frame.cascades.at(i), frame.height, frame.cone, linearSampler_);
      }
      frame.sdfSet = CreateSet(frame.scene, frame.seeds.at(finalSeed_), frame.sdf, frame.scene,
                               frame.sdf, frame.sdf, frame.height, frame.cone, sampler_);
      // Cascade zero always writes atlas zero, independently of cascade count.
      frame.resolveSet = CreateSet(frame.scene, frame.cascades.at(0), frame.irradiance, frame.sdf,
                                   frame.irradianceDirX, frame.irradianceDirY, frame.height,
                                   frame.cone, linearSampler_);

      frame.directLightBuffer = Buffer::CreateBuffer(
         sizeof(DirectLightBufferGPU), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
         VkMemoryPropertyFlags{VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT}
            | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
      const DirectLightBufferGPU emptyLights = {};
      std::memcpy(frame.directLightBuffer.mappedMemory_, &emptyLights, sizeof(emptyLights));

      VkDescriptorSetAllocateInfo directAlloc = {};
      directAlloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
      directAlloc.descriptorPool = descriptorPool_;
      directAlloc.descriptorSetCount = 1;
      directAlloc.pSetLayouts = &directSetLayout_;
      vk_check_error(vkAllocateDescriptorSets(Data::vk_device, &directAlloc, &frame.directSet),
                     "Failed to allocate direct light descriptor set");

      const std::array< VkDescriptorImageInfo, 6 > directImages = {
         {
            {.sampler = sampler_,
             .imageView = frame.scene.view,
             .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {.sampler = sampler_,
             .imageView = frame.sdf.view,
             .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {.sampler = sampler_,
             .imageView = frame.height.view,
             .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {.sampler = VK_NULL_HANDLE,
             .imageView = frame.irradiance.view,
             .imageLayout = VK_IMAGE_LAYOUT_GENERAL},
            {.sampler = VK_NULL_HANDLE,
             .imageView = frame.irradianceDirX.view,
             .imageLayout = VK_IMAGE_LAYOUT_GENERAL},
            {.sampler = VK_NULL_HANDLE,
             .imageView = frame.irradianceDirY.view,
             .imageLayout = VK_IMAGE_LAYOUT_GENERAL},
         },
      };
      const VkDescriptorBufferInfo directBufInfo = {
         .buffer = frame.directLightBuffer.buffer_,
         .offset = 0,
         .range = sizeof(DirectLightBufferGPU),
      };
      std::array< VkWriteDescriptorSet, 7 > directWrites = {};
      for (uint32_t i = 0; i < 6; ++i)
      {
         directWrites.at(i).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
         directWrites.at(i).dstSet = frame.directSet;
         directWrites.at(i).dstBinding = i;
         directWrites.at(i).descriptorCount = 1;
         directWrites.at(i).descriptorType = (i <= 2) ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
                                                      : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
         directWrites.at(i).pImageInfo = &directImages.at(i);
      }
      directWrites.at(6).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      directWrites.at(6).dstSet = frame.directSet;
      directWrites.at(6).dstBinding = 6;
      directWrites.at(6).descriptorCount = 1;
      directWrites.at(6).descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      directWrites.at(6).pBufferInfo = &directBufInfo;
      vkUpdateDescriptorSets(Data::vk_device, static_cast< uint32_t >(directWrites.size()),
                             directWrites.data(), 0, nullptr);
   }
   Command::PipelineBarrier(commandBuffer, initBarriers);
   Command::EndSingleTimeCommands(commandBuffer);
   hasHistory_ = false;
}

void
RadianceCascades::Record(VkCommandBuffer commandBuffer, const RenderData& renderData,
                         uint32_t frameIndex, GpuProfiler* gpuProfiler)
{
   const auto lighting = SanitizeLighting(renderData.lighting);
   if (!lighting.enabled)
   {
      hasHistory_ = false;
      return;
   }
   const GpuProfiler::ScopedPass totalPass(gpuProfiler, commandBuffer, frameIndex,
                                           "Radiance Cascades");
   const auto& frame = frames_.at(frameIndex);
   const auto viewProj = renderData.projMat * renderData.viewMat;
   const auto capture = GetLightingCapture(viewProj, layout_, lighting);
   const float coverageScale = GetLightingCoverageScale(lighting);

   {
      const GpuProfiler::ScopedPass scenePass(gpuProfiler, commandBuffer, frameIndex,
                                              "RC: Scene Capture");
      const std::array< VkImageMemoryBarrier2, 3 > scenePreBarriers = {{
         Command::MakeImageBarrier(frame.scene.image, VK_IMAGE_LAYOUT_UNDEFINED,
                                   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_NONE,
                                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                   VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT),
         Command::MakeImageBarrier(frame.height.image, VK_IMAGE_LAYOUT_UNDEFINED,
                                   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_NONE,
                                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                   VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT),
         Command::MakeImageBarrier(frame.cone.image, VK_IMAGE_LAYOUT_UNDEFINED,
                                   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_NONE,
                                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                   VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT),
      }};
      Command::PipelineBarrier(commandBuffer, scenePreBarriers);

      std::array< VkRenderingAttachmentInfo, 3 > colorAttachments = {};
      colorAttachments.at(0).sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
      colorAttachments.at(0).imageView = frame.scene.view;
      colorAttachments.at(0).imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      colorAttachments.at(0).loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      colorAttachments.at(0).storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      colorAttachments.at(0).clearValue = {};

      colorAttachments.at(1).sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
      colorAttachments.at(1).imageView = frame.height.view;
      colorAttachments.at(1).imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      colorAttachments.at(1).loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      colorAttachments.at(1).storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      colorAttachments.at(1).clearValue = {};

      colorAttachments.at(2).sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
      colorAttachments.at(2).imageView = frame.cone.view;
      colorAttachments.at(2).imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      colorAttachments.at(2).loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      colorAttachments.at(2).storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      colorAttachments.at(2).clearValue = {};

      VkRenderingInfo renderingInfo = {};
      renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
      renderingInfo.renderArea.extent = {.width = layout_.width, .height = layout_.height};
      renderingInfo.layerCount = 1;
      renderingInfo.colorAttachmentCount = static_cast< uint32_t >(colorAttachments.size());
      renderingInfo.pColorAttachments = colorAttachments.data();

      vkCmdBeginRendering(commandBuffer, &renderingInfo);
      const VkViewport viewport = {
         .x = 0.0f,
         .y = 0.0f,
         .width = static_cast< float >(layout_.width),
         .height = static_cast< float >(layout_.height),
         .minDepth = 0.0f,
         .maxDepth = 1.0f,
      };
      const VkRect2D scissor = {
         .offset = {.x = 0, .y = 0},
         .extent = {.width = layout_.width, .height = layout_.height},
      };
      vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
      vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
      vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, scenePipeline_);
      const std::array< VkDescriptorSet, 2 > sceneSets = {
         renderData.descriptorSets.at(frameIndex),
         historySet_,
      };
      vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, sceneLayout_, 0,
                              static_cast< uint32_t >(sceneSets.size()), sceneSets.data(), 0,
                              nullptr);
      const SceneCapturePushConstants scenePush = {
         .prevViewProj = hasHistory_ ? prevViewProj_ : viewProj,
         .prevCapture =
            {
               hasHistory_ ? prevCoverageScale_ : coverageScale,
               hasHistory_ ? prevUvOffset_.x : capture.uvOffset.x,
               hasHistory_ ? prevUvOffset_.y : capture.uvOffset.y,
               hasHistory_ ? lighting.bounce : 0.0f,
            },
         .lightingExtent =
            {
               static_cast< float >(layout_.width),
               static_cast< float >(layout_.height),
               coverageScale,
               0.0f,
            },
      };
      vkCmdPushConstants(
         commandBuffer, sceneLayout_,
         VkShaderStageFlags{VK_SHADER_STAGE_VERTEX_BIT} | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
         sizeof(scenePush), &scenePush);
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
      const std::array< VkImageMemoryBarrier2, 3 > scenePostBarriers = {{
         Command::MakeImageBarrier(frame.scene.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                   VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT),
         Command::MakeImageBarrier(frame.height.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                   VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT),
         Command::MakeImageBarrier(frame.cone.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                   VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT),
      }};
      Command::PipelineBarrier(commandBuffer, scenePostBarriers);
   }

   CascadePushConstants push = {
      .extent = {static_cast< int32_t >(layout_.width), static_cast< int32_t >(layout_.height)},
      .cascade = 0,
      .cascadeCount = static_cast< int32_t >(layout_.count),
      .jump = 0,
      .gridOrigin = capture.gridOrigin,
   };
   const auto dispatchBound = [&](VkDescriptorSet set, uint32_t width, uint32_t height) {
      vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 1,
                              &set, 0, nullptr);
      vkCmdPushConstants(commandBuffer, computeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                         sizeof(push), &push);
      vkCmdDispatch(commandBuffer, (width + 7u) / 8u, (height + 7u) / 8u, 1);
   };
   const auto transitionPingPong = [&](VkImage prevOutput, VkImage nextOutput) {
      const std::array< VkImageMemoryBarrier2, 2 > barriers = {{
         Command::MakeImageBarrier(prevOutput, VK_IMAGE_LAYOUT_GENERAL,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT),
         Command::MakeImageBarrier(nextOutput, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_NONE,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT),
      }};
      Command::PipelineBarrier(commandBuffer, barriers);
   };

   // Seed pass + JFA+1 in RG16UI, then convert to R16F Euclidean distance field.
   uint32_t lastSeedOutput = 0;
   {
      const GpuProfiler::ScopedPass jfaPass(gpuProfiler, commandBuffer, frameIndex,
                                            "RC: Distance & JFA");
      vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, distancePipeline_);
      Command::TransitionImage(commandBuffer, frame.seeds.at(0).image, VK_IMAGE_LAYOUT_UNDEFINED,
                               VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                               VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                               VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
      dispatchBound(frame.distanceSets.at(0), layout_.width, layout_.height);

      uint32_t output = 1;
      for (auto jump = firstJump_; jump > 0; jump /= 2)
      {
         transitionPingPong(frame.seeds.at(1u - output).image, frame.seeds.at(output).image);
         push.jump = static_cast< int32_t >(jump);
         dispatchBound(frame.distanceSets.at(output), layout_.width, layout_.height);
         output = 1u - output;
      }
      transitionPingPong(frame.seeds.at(1u - output).image, frame.seeds.at(output).image);
      push.jump = 1;
      dispatchBound(frame.distanceSets.at(output), layout_.width, layout_.height);
      lastSeedOutput = output;
   }
   {
      const GpuProfiler::ScopedPass sdfPass(gpuProfiler, commandBuffer, frameIndex, "RC: SDF");
      transitionPingPong(frame.seeds.at(lastSeedOutput).image, frame.sdf.image);
      vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, sdfPipeline_);
      dispatchBound(frame.sdfSet, layout_.width, layout_.height);
   }

   {
      const GpuProfiler::ScopedPass cascadePass(gpuProfiler, commandBuffer, frameIndex,
                                                "RC: Cascade Merge");
      static constexpr std::array< const char*, 6 > cascadePassNames = {
         "RC: Cascade 0", "RC: Cascade 1", "RC: Cascade 2",
         "RC: Cascade 3", "RC: Cascade 4", "RC: Cascade 5",
      };
      VkImage prevImage = frame.sdf.image;
      for (uint32_t cascade = layout_.count; cascade-- > 0;)
      {
         const auto target = cascade % 2u;
         transitionPingPong(prevImage, frame.cascades.at(target).image);
         const GpuProfiler::ScopedPass levelPass(
            gpuProfiler, commandBuffer, frameIndex,
            cascadePassNames.at(std::min< size_t >(cascade, cascadePassNames.size() - 1U)));
         size_t mode = 3U;
         if ((cascade + 1U) >= layout_.count)
         {
            mode = 0U;
         }
         else if (cascade == 0U)
         {
            mode = 1U;
         }
         else if (cascade <= 2U)
         {
            mode = 2U;
         }
         vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, cascadePipelines_.at(mode));
         push.cascade = static_cast< int32_t >(cascade);
         const auto spacing = 2u << cascade;
         const auto width = (((layout_.width + spacing - 1u) / spacing) + 2u) * spacing;
         const auto height = (((layout_.height + spacing - 1u) / spacing) + 2u) * spacing;
         dispatchBound(frame.cascadeSets.at(target), width, height);
         prevImage = frame.cascades.at(target).image;
      }
   }

   {
      const GpuProfiler::ScopedPass resolvePass(gpuProfiler, commandBuffer, frameIndex,
                                                "RC: Irradiance Resolve");
      const VkPipelineStageFlags2 resolveSrcStages = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT
                                                     | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT
                                                     | VK_PIPELINE_STAGE_2_COPY_BIT;
      const std::array< VkImageMemoryBarrier2, 4 > resolvePreBarriers = {{
         Command::MakeImageBarrier(frame.cascades.at(0).image, VK_IMAGE_LAYOUT_GENERAL,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT),
         Command::MakeImageBarrier(frame.irradiance.image, VK_IMAGE_LAYOUT_UNDEFINED,
                                   VK_IMAGE_LAYOUT_GENERAL, resolveSrcStages, VK_ACCESS_2_NONE,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT),
         Command::MakeImageBarrier(frame.irradianceDirX.image, VK_IMAGE_LAYOUT_UNDEFINED,
                                   VK_IMAGE_LAYOUT_GENERAL, resolveSrcStages, VK_ACCESS_2_NONE,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT),
         Command::MakeImageBarrier(frame.irradianceDirY.image, VK_IMAGE_LAYOUT_UNDEFINED,
                                   VK_IMAGE_LAYOUT_GENERAL, resolveSrcStages, VK_ACCESS_2_NONE,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT),
      }};
      Command::PipelineBarrier(commandBuffer, resolvePreBarriers);

      vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, resolvePipeline_);
      dispatchBound(frame.resolveSet, layout_.width, layout_.height);
   }

   if (!renderData.directLights.empty())
   {
      DirectLightBufferGPU gpuLights = {};
      const glm::vec2 extentF(static_cast< float >(layout_.width),
                              static_cast< float >(layout_.height));

      for (const auto& [slotIdx, src] : renderData.directLights)
      {
         (void)slotIdx;
         if (gpuLights.count >= MAX_DIRECT_LIGHTS)
         {
            break;
         }

         const glm::vec4 clip = viewProj * glm::vec4(src.worldPos, 0.0f, 1.0f);
         if (std::abs(clip.w) < 1e-6f)
         {
            continue;
         }
         const glm::vec2 ndc =
            (glm::vec2(clip.x, clip.y) / (clip.w * coverageScale)) + (2.0f * capture.uvOffset);
         const glm::vec2 pixelPos = ((ndc * 0.5f) + 0.5f) * extentF;

         const glm::vec4 clipStep = viewProj * glm::vec4(src.worldRadius, 0.0f, 0.0f, 0.0f);
         const float pixelRadius = glm::length(
            (glm::vec2(clipStep.x, clipStep.y) / (std::abs(clip.w) * coverageScale)) * 0.5f
            * extentF);
         if (pixelRadius <= 0.5f)
         {
            continue;
         }

         if (pixelPos.x + pixelRadius < 0.0f || pixelPos.x - pixelRadius > extentF.x
             || pixelPos.y + pixelRadius < 0.0f || pixelPos.y - pixelRadius > extentF.y)
         {
            continue;
         }

         glm::vec2 captureDir(1.0f, 0.0f);
         if (src.cosOuter > -1.5f)
         {
            const glm::vec4 clipDir = viewProj * glm::vec4(src.worldConeDir, 0.0f, 0.0f);
            const glm::vec2 pixelDir = glm::vec2(clipDir.x, clipDir.y) * extentF;
            const float dirLen = glm::length(pixelDir);
            if (dirLen > 1e-6f)
            {
               captureDir = pixelDir / dirLen;
            }
         }

         gpuLights.lights.at(gpuLights.count) = {
            .posRadiusElev = {pixelPos.x, pixelPos.y, pixelRadius, src.elevation},
            .colorFlags = {src.color.x, src.color.y, src.color.z,
                           src.ignoreHostOccluder ? 1.0f : 0.0f},
            .coneDirCos = {captureDir.x, captureDir.y, src.cosOuter, src.cosInner},
         };
         ++gpuLights.count;
      }

      if (gpuLights.count > 0U)
      {
         const GpuProfiler::ScopedPass directPass(gpuProfiler, commandBuffer, frameIndex,
                                                  "RC: Direct Elevated Lights");
         const size_t uploadBytes = 16U + (static_cast< size_t >(gpuLights.count) * sizeof(DirectLightCaptureGPU));
         std::memcpy(frame.directLightBuffer.mappedMemory_, &gpuLights, uploadBytes);

         const std::array< VkImageMemoryBarrier2, 3 > directPreBarriers = {{
            Command::MakeImageBarrier(
               frame.irradiance.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
               VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
               VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
               VkAccessFlags2{VK_ACCESS_2_SHADER_STORAGE_READ_BIT}
                  | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT),
            Command::MakeImageBarrier(
               frame.irradianceDirX.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
               VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
               VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
               VkAccessFlags2{VK_ACCESS_2_SHADER_STORAGE_READ_BIT}
                  | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT),
            Command::MakeImageBarrier(
               frame.irradianceDirY.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
               VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
               VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
               VkAccessFlags2{VK_ACCESS_2_SHADER_STORAGE_READ_BIT}
                  | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT),
         }};
         Command::PipelineBarrier(commandBuffer, directPreBarriers);

         const DirectLightPushConstants directPush = {
            .extent = {static_cast< int32_t >(layout_.width),
                       static_cast< int32_t >(layout_.height)},
            .lightCount = static_cast< int32_t >(gpuLights.count),
            .padding = 0,
         };
         vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, directPipeline_);
         vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, directLayout_, 0, 1,
                                 &frame.directSet, 0, nullptr);
         vkCmdPushConstants(commandBuffer, directLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                            sizeof(directPush), &directPush);
         vkCmdDispatch(commandBuffer, (layout_.width + 7u) / 8u, (layout_.height + 7u) / 8u, 1);
      }
   }

   if (lighting.bounce > 0.001f)
   {
      const std::array< VkImageMemoryBarrier2, 4 > preCopyBarriers = {{
         Command::MakeImageBarrier(frame.irradianceDirX.image, VK_IMAGE_LAYOUT_GENERAL,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT),
         Command::MakeImageBarrier(frame.irradianceDirY.image, VK_IMAGE_LAYOUT_GENERAL,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT),
         Command::MakeImageBarrier(frame.irradiance.image, VK_IMAGE_LAYOUT_GENERAL,
                                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                                   VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT),
         Command::MakeImageBarrier(historyIrradiance_.image,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_NONE,
                                   VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT),
      }};
      Command::PipelineBarrier(commandBuffer, preCopyBarriers);

      const VkImageCopy copyRegion = {
         .srcSubresource =
            {
               .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
               .mipLevel = 0,
               .baseArrayLayer = 0,
               .layerCount = 1,
            },
         .srcOffset = {.x = 0, .y = 0, .z = 0},
         .dstSubresource =
            {
               .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
               .mipLevel = 0,
               .baseArrayLayer = 0,
               .layerCount = 1,
            },
         .dstOffset = {.x = 0, .y = 0, .z = 0},
         .extent = {.width = layout_.width, .height = layout_.height, .depth = 1},
      };
      vkCmdCopyImage(commandBuffer, frame.irradiance.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     historyIrradiance_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                     &copyRegion);

      const std::array< VkImageMemoryBarrier2, 2 > postCopyBarriers = {{
         Command::MakeImageBarrier(frame.irradiance.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_NONE,
                                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT),
         Command::MakeImageBarrier(historyIrradiance_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT),
      }};
      Command::PipelineBarrier(commandBuffer, postCopyBarriers);

      prevViewProj_ = viewProj;
      prevCoverageScale_ = coverageScale;
      prevUvOffset_ = capture.uvOffset;
      hasHistory_ = true;
   }
   else
   {
      const std::array< VkImageMemoryBarrier2, 3 > resolvePostBarriers = {{
         Command::MakeImageBarrier(frame.irradiance.image, VK_IMAGE_LAYOUT_GENERAL,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT),
         Command::MakeImageBarrier(frame.irradianceDirX.image, VK_IMAGE_LAYOUT_GENERAL,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT),
         Command::MakeImageBarrier(frame.irradianceDirY.image, VK_IMAGE_LAYOUT_GENERAL,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT),
      }};
      Command::PipelineBarrier(commandBuffer, resolvePostBarriers);
      hasHistory_ = false;
   }
}

VkDescriptorImageInfo
RadianceCascades::GetIrradiance(uint32_t frame) const
{
   return {
      .sampler = linearSampler_,
      .imageView = frames_.at(frame).irradiance.view,
      .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
   };
}

VkDescriptorImageInfo
RadianceCascades::GetIrradianceDirX(uint32_t frame) const
{
   return {
      .sampler = linearSampler_,
      .imageView = frames_.at(frame).irradianceDirX.view,
      .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
   };
}

VkDescriptorImageInfo
RadianceCascades::GetIrradianceDirY(uint32_t frame) const
{
   return {
      .sampler = linearSampler_,
      .imageView = frames_.at(frame).irradianceDirY.view,
      .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
   };
}

VkImage
RadianceCascades::GetIrradianceImage(uint32_t frame) const
{
   return frames_.at(frame).irradiance.image;
}

VkImage
RadianceCascades::GetIrradianceDirXImage(uint32_t frame) const
{
   return frames_.at(frame).irradianceDirX.image;
}

VkImage
RadianceCascades::GetIrradianceDirYImage(uint32_t frame) const
{
   return frames_.at(frame).irradianceDirY.image;
}

void
RadianceCascades::Destroy()
{
   vkDestroyDescriptorPool(Data::vk_device, descriptorPool_, nullptr);
   DestroyImage(historyIrradiance_);
   for (auto& frame : frames_)
   {
      DestroyImage(frame.scene);
      DestroyImage(frame.height);
      DestroyImage(frame.cone);
      DestroyImage(frame.sdf);
      DestroyImage(frame.irradiance);
      DestroyImage(frame.irradianceDirX);
      DestroyImage(frame.irradianceDirY);
      for (auto& image : frame.seeds)
      {
         DestroyImage(image);
      }
      for (auto& image : frame.cascades)
      {
         DestroyImage(image);
      }
      frame.directLightBuffer.Destroy();
   }
   for (auto* const pipeline :
        {scenePipeline_, distancePipeline_, sdfPipeline_, resolvePipeline_, directPipeline_})
   {
      vkDestroyPipeline(Data::vk_device, pipeline, nullptr);
   }
   for (auto* const pipeline : cascadePipelines_)
   {
      vkDestroyPipeline(Data::vk_device, pipeline, nullptr);
   }
   vkDestroyPipelineLayout(Data::vk_device, sceneLayout_, nullptr);
   vkDestroyPipelineLayout(Data::vk_device, computeLayout_, nullptr);
   vkDestroyPipelineLayout(Data::vk_device, directLayout_, nullptr);
   vkDestroyDescriptorSetLayout(Data::vk_device, historySetLayout_, nullptr);
   vkDestroyDescriptorSetLayout(Data::vk_device, computeSetLayout_, nullptr);
   vkDestroyDescriptorSetLayout(Data::vk_device, directSetLayout_, nullptr);
   vkDestroySampler(Data::vk_device, sampler_, nullptr);
   vkDestroySampler(Data::vk_device, linearSampler_, nullptr);
   *this = {};
}

} // namespace looper::renderer
