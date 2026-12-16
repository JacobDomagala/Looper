#include "radiance_cascades.hpp"

#include "command.hpp"
#include "shader.hpp"
#include "texture.hpp"
#include "utils/file_manager.hpp"
#include "vulkan_common.hpp"

#include <algorithm>
#include <cstring>
#include <vector>

namespace looper::renderer {
namespace {
constexpr VkFormat RADIANCE_FORMAT = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkFormat SEED_FORMAT = VK_FORMAT_R16G16_UINT;
constexpr VkFormat SDF_FORMAT = VK_FORMAT_R16_SFLOAT;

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

struct SceneCapturePushConstants
{
   glm::mat4 prevViewProj = glm::mat4(1.0f);
   glm::vec4 prevCapture = {1.0f, 0.0f, 0.0f, 0.0f}; // coverageScale, uvOffset.xy, bounce
   glm::vec4 lightingExtent = {1.0f, 1.0f, 0.0f, 0.0f};
};
static_assert(sizeof(SceneCapturePushConstants) == 96);

void
TransitionImage(VkCommandBuffer commandBuffer, VkImage image, VkImageLayout oldLayout,
                VkImageLayout newLayout, VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage)
{
   VkImageMemoryBarrier barrier = {};
   barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
   barrier.oldLayout = oldLayout;
   barrier.newLayout = newLayout;
   barrier.srcAccessMask = srcAccess;
   barrier.dstAccessMask = dstAccess;
   barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   barrier.image = image;
   barrier.subresourceRange = {
      .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
      .baseMipLevel = 0,
      .levelCount = 1,
      .baseArrayLayer = 0,
      .layerCount = 1,
   };
   vkCmdPipelineBarrier(commandBuffer, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}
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
   VkAttachmentDescription const attachment = {
      .flags = {},
      .format = RADIANCE_FORMAT,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
      .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
      .finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
   };
   VkAttachmentReference const colorReference = {
      .attachment = 0,
      .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
   };
   VkSubpassDescription subpass = {};
   subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
   subpass.colorAttachmentCount = 1;
   subpass.pColorAttachments = &colorReference;
   std::array< VkSubpassDependency, 2 > dependencies = {};
   dependencies.at(0).srcSubpass = VK_SUBPASS_EXTERNAL;
   dependencies.at(0).dstSubpass = 0;
   dependencies.at(0).srcStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
   dependencies.at(0).dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
   dependencies.at(0).srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
   dependencies.at(0).dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
   dependencies.at(1).srcSubpass = 0;
   dependencies.at(1).dstSubpass = VK_SUBPASS_EXTERNAL;
   dependencies.at(1).srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
   dependencies.at(1).dstStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
   dependencies.at(1).srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
   dependencies.at(1).dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
   VkRenderPassCreateInfo passInfo = {};
   passInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
   passInfo.attachmentCount = 1;
   passInfo.pAttachments = &attachment;
   passInfo.subpassCount = 1;
   passInfo.pSubpasses = &subpass;
   passInfo.dependencyCount = static_cast< uint32_t >(dependencies.size());
   passInfo.pDependencies = dependencies.data();
   vk_check_error(vkCreateRenderPass(Data::vk_device, &passInfo, nullptr, &scenePass_),
                  "Failed to create lighting scene render pass");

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

   auto [vertexShader, fragmentShader] = VulkanShader::CreateShader(
      Data::vk_device, "radiance_scene.vert.spv", "radiance_scene.frag.spv");
   const auto stages = std::to_array({vertexShader.shaderInfo, fragmentShader.shaderInfo});
   const auto binding = Vertex::getBindingDescription();
   const auto attributes = Vertex::getAttributeDescriptions();
   VkPipelineVertexInputStateCreateInfo vertexInput = {};
   vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
   vertexInput.vertexBindingDescriptionCount = 1;
   vertexInput.pVertexBindingDescriptions = &binding;
   vertexInput.vertexAttributeDescriptionCount = static_cast< uint32_t >(attributes.size());
   vertexInput.pVertexAttributeDescriptions = attributes.data();
   VkPipelineInputAssemblyStateCreateInfo assembly = {};
   assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
   assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
   VkPipelineViewportStateCreateInfo viewport = {};
   viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
   viewport.viewportCount = 1;
   viewport.scissorCount = 1;
   const auto dynamicStates = std::to_array({VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR});
   VkPipelineDynamicStateCreateInfo dynamic = {};
   dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
   dynamic.dynamicStateCount = static_cast< uint32_t >(dynamicStates.size());
   dynamic.pDynamicStates = dynamicStates.data();
   VkPipelineRasterizationStateCreateInfo raster = {};
   raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
   raster.polygonMode = VK_POLYGON_MODE_FILL;
   raster.cullMode = VK_CULL_MODE_NONE;
   raster.lineWidth = 1.0f;
   VkPipelineMultisampleStateCreateInfo const samples = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .pNext = {},
      .flags = {},
      .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
      .sampleShadingEnable = {},
      .minSampleShading = {},
      .pSampleMask = {},
      .alphaToCoverageEnable = {},
      .alphaToOneEnable = {},
   };
   VkPipelineColorBlendAttachmentState blend = {};
   blend.blendEnable = VK_TRUE;
   blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
   blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
   blend.colorBlendOp = VK_BLEND_OP_ADD;
   blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
   blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
   blend.alphaBlendOp = VK_BLEND_OP_ADD;
   blend.colorWriteMask = VkColorComponentFlags{VK_COLOR_COMPONENT_R_BIT} | VK_COLOR_COMPONENT_G_BIT
                          | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
   VkPipelineColorBlendStateCreateInfo blending = {};
   blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
   blending.attachmentCount = 1;
   blending.pAttachments = &blend;
   VkGraphicsPipelineCreateInfo pipelineInfo = {};
   pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
   pipelineInfo.stageCount = static_cast< uint32_t >(stages.size());
   pipelineInfo.pStages = stages.data();
   pipelineInfo.pVertexInputState = &vertexInput;
   pipelineInfo.pInputAssemblyState = &assembly;
   pipelineInfo.pViewportState = &viewport;
   pipelineInfo.pRasterizationState = &raster;
   pipelineInfo.pMultisampleState = &samples;
   pipelineInfo.pColorBlendState = &blending;
   pipelineInfo.pDynamicState = &dynamic;
   pipelineInfo.layout = sceneLayout_;
   pipelineInfo.renderPass = scenePass_;
   vk_check_error(vkCreateGraphicsPipelines(Data::vk_device, VK_NULL_HANDLE, 1, &pipelineInfo,
                                            nullptr, &scenePipeline_),
                  "Failed to create lighting scene pipeline");
   vertexShader.Destroy();
   fragmentShader.Destroy();
}

VkPipeline
RadianceCascades::CreateComputePipeline(const char* shader) const
{
   const auto bytes = FileManager::ReadBinaryFile(SHADERS_DIR / shader);
   // Copy to aligned storage: vector<char> does not guarantee uint32_t alignment.
   utils::Assert(!bytes.empty() && bytes.size() % sizeof(uint32_t) == 0,
                 "Invalid radiance cascades shader");
   std::vector< uint32_t > words(bytes.size() / sizeof(uint32_t));
   memcpy(words.data(), bytes.data(), bytes.size());
   VkShaderModuleCreateInfo moduleInfo = {};
   moduleInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
   moduleInfo.codeSize = bytes.size();
   moduleInfo.pCode = words.data();
   VkShaderModule module = VK_NULL_HANDLE;
   vk_check_error(vkCreateShaderModule(Data::vk_device, &moduleInfo, nullptr, &module),
                  "Failed to load radiance cascades shader");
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
            .pSpecializationInfo = {},
         },
      .layout = computeLayout_,
      .basePipelineHandle = {},
      .basePipelineIndex = {},
   };
   VkPipeline result = VK_NULL_HANDLE;
   const auto status =
      vkCreateComputePipelines(Data::vk_device, VK_NULL_HANDLE, 1, &info, nullptr, &result);
   vkDestroyShaderModule(Data::vk_device, module, nullptr);
   vk_check_error(status, "Failed to create radiance cascades compute pipeline");
   return result;
}

VkDescriptorSet
RadianceCascades::CreateSet(const Image& scene, const Image& input, const Image& output0,
                            const Image& sdf, const Image& output1, const Image& output2) const
{
   VkDescriptorSetAllocateInfo allocation = {};
   allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
   allocation.descriptorPool = descriptorPool_;
   allocation.descriptorSetCount = 1;
   allocation.pSetLayouts = &computeSetLayout_;
   VkDescriptorSet result = VK_NULL_HANDLE;
   vk_check_error(vkAllocateDescriptorSets(Data::vk_device, &allocation, &result),
                  "Failed to allocate radiance cascades descriptors");
   const std::array< VkDescriptorImageInfo, 6 > images = {
      {
         {
            .sampler = sampler_,
            .imageView = scene.view,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
         },
         {
            .sampler = sampler_,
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
      },
   };
   std::array< VkWriteDescriptorSet, 6 > writes = {};
   for (uint32_t i = 0; i < writes.size(); ++i)
   {
      writes.at(i).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      writes.at(i).dstSet = result;
      writes.at(i).dstBinding = i;
      writes.at(i).descriptorCount = 1;
      writes.at(i).descriptorType = (i == 2 || i >= 4) ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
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
   layout_ = GetCascadeLayout(renderData.swapChainExtent.width, renderData.swapChainExtent.height);
   for (const auto format : {RADIANCE_FORMAT, SEED_FORMAT, SDF_FORMAT})
   {
      VkFormatProperties properties = {};
      vkGetPhysicalDeviceFormatProperties(Data::vk_physicalDevice, format, &properties);
      VkFormatFeatureFlags required =
         VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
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

   std::array< VkDescriptorSetLayoutBinding, 6 > bindings = {};
   for (uint32_t i = 0; i < bindings.size(); ++i)
   {
      bindings.at(i).binding = i;
      bindings.at(i).descriptorCount = 1;
      bindings.at(i).descriptorType = (i == 2 || i >= 4) ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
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
   distancePipeline_ = CreateComputePipeline("radiance_distance.comp.spv");
   sdfPipeline_ = CreateComputePipeline("radiance_sdf.comp.spv");
   cascadePipeline_ = CreateComputePipeline("radiance_cascade.comp.spv");
   resolvePipeline_ = CreateComputePipeline("radiance_resolve.comp.spv");
   constexpr uint32_t computeSetCount = MAX_FRAMES_IN_FLIGHT * 6;
   constexpr uint32_t totalSetCount = computeSetCount + 1; // +1 for bounce history set.
   const std::array< VkDescriptorPoolSize, 2 > sizes = {
      {
         {
            .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = (computeSetCount * 3) + 1,
         },
         {
            .type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            .descriptorCount = computeSetCount * 3,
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
   TransitionImage(commandBuffer, historyIrradiance_.image, VK_IMAGE_LAYOUT_UNDEFINED,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                   VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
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
   TransitionImage(commandBuffer, historyIrradiance_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                   VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);

   for (auto& frame : frames_)
   {
      frame.scene = CreateImage(layout_.width, layout_.height, RADIANCE_FORMAT,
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
      for (const auto* image : {
              &frame.scene,
              frame.seeds.data(),
              &frame.seeds.at(1),
              &frame.sdf,
              frame.cascades.data(),
              &frame.cascades.at(1),
              &frame.irradiance,
              &frame.irradianceDirX,
              &frame.irradianceDirY,
           })
      {
         TransitionImage(commandBuffer, image->image, VK_IMAGE_LAYOUT_UNDEFINED,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, VK_ACCESS_SHADER_READ_BIT,
                         VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT
                            | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
      }
      VkFramebufferCreateInfo framebufferInfo = {};
      framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
      framebufferInfo.renderPass = scenePass_;
      framebufferInfo.attachmentCount = 1;
      framebufferInfo.pAttachments = &frame.scene.view;
      framebufferInfo.width = layout_.width;
      framebufferInfo.height = layout_.height;
      framebufferInfo.layers = 1;
      vk_check_error(
         vkCreateFramebuffer(Data::vk_device, &framebufferInfo, nullptr, &frame.framebuffer),
         "Failed to create lighting framebuffer");
      for (uint32_t i = 0; i < 2; ++i)
      {
         frame.distanceSets.at(i) =
            CreateSet(frame.scene, frame.seeds.at(1u - i), frame.seeds.at(i), frame.sdf,
                      frame.seeds.at(i), frame.seeds.at(i));
         frame.cascadeSets.at(i) =
            CreateSet(frame.scene, frame.cascades.at(1u - i), frame.cascades.at(i), frame.sdf,
                      frame.cascades.at(i), frame.cascades.at(i));
      }
      frame.sdfSet = CreateSet(frame.scene, frame.seeds.at(finalSeed_), frame.sdf, frame.scene,
                               frame.sdf, frame.sdf);
      // Cascade zero always writes atlas zero, independently of cascade count.
      frame.resolveSet = CreateSet(frame.scene, frame.cascades.at(0), frame.irradiance, frame.sdf,
                                   frame.irradianceDirX, frame.irradianceDirY);
   }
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
      const VkClearValue clear = {};
      VkRenderPassBeginInfo begin = {};
      begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
      begin.renderPass = scenePass_;
      begin.framebuffer = frame.framebuffer;
      begin.renderArea.extent = {.width = layout_.width, .height = layout_.height};
      begin.clearValueCount = 1;
      begin.pClearValues = &clear;
      vkCmdBeginRenderPass(commandBuffer, &begin, VK_SUBPASS_CONTENTS_INLINE);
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
               0.0f,
               0.0f,
            },
      };
      vkCmdPushConstants(
         commandBuffer, sceneLayout_,
         VkShaderStageFlags{VK_SHADER_STAGE_VERTEX_BIT} | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
         sizeof(scenePush), &scenePush);
      const VkDeviceSize offset = 0;
      for (uint32_t layer = NUM_LAYERS; layer-- > 0;)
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
      vkCmdEndRenderPass(commandBuffer);
   }

   CascadePushConstants push = {
      .extent = {static_cast< int32_t >(layout_.width), static_cast< int32_t >(layout_.height)},
      .cascade = 0,
      .cascadeCount = static_cast< int32_t >(layout_.count),
      .jump = 0,
      .gridOrigin = capture.gridOrigin,
   };
   const auto dispatchImage = [&](VkPipeline pipeline, VkDescriptorSet set, VkImage outputImage,
                                  uint32_t width, uint32_t height) {
      TransitionImage(commandBuffer, outputImage, VK_IMAGE_LAYOUT_UNDEFINED,
                      VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_SHADER_READ_BIT,
                      VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                      VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
      vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
      vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 1,
                              &set, 0, nullptr);
      vkCmdPushConstants(commandBuffer, computeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                         sizeof(push), &push);
      vkCmdDispatch(commandBuffer, (width + 7u) / 8u, (height + 7u) / 8u, 1);
      TransitionImage(commandBuffer, outputImage, VK_IMAGE_LAYOUT_GENERAL,
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_WRITE_BIT,
                      VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                      VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
   };

   // Seed pass + JFA+1 in RG16UI, then convert to R16F Euclidean distance field.
   {
      const GpuProfiler::ScopedPass jfaPass(gpuProfiler, commandBuffer, frameIndex,
                                            "RC: Distance & JFA");
      dispatchImage(distancePipeline_, frame.distanceSets.at(0), frame.seeds.at(0).image,
                    layout_.width, layout_.height);
      uint32_t output = 1;
      for (auto jump = firstJump_; jump > 0; jump /= 2)
      {
         push.jump = static_cast< int32_t >(jump);
         dispatchImage(distancePipeline_, frame.distanceSets.at(output),
                       frame.seeds.at(output).image, layout_.width, layout_.height);
         output = 1u - output;
      }
      push.jump = 1;
      dispatchImage(distancePipeline_, frame.distanceSets.at(output), frame.seeds.at(output).image,
                    layout_.width, layout_.height);
   }
   {
      const GpuProfiler::ScopedPass sdfPass(gpuProfiler, commandBuffer, frameIndex, "RC: SDF");
      dispatchImage(sdfPipeline_, frame.sdfSet, frame.sdf.image, layout_.width, layout_.height);
   }

   {
      const GpuProfiler::ScopedPass cascadePass(gpuProfiler, commandBuffer, frameIndex,
                                                "RC: Cascade Merge");
      for (uint32_t cascade = layout_.count; cascade-- > 0;)
      {
         push.cascade = static_cast< int32_t >(cascade);
         const auto spacing = 2u << cascade;
         const auto width = (((layout_.width + spacing - 1u) / spacing) + 2u) * spacing;
         const auto height = (((layout_.height + spacing - 1u) / spacing) + 2u) * spacing;
         const auto target = cascade % 2u;
         dispatchImage(cascadePipeline_, frame.cascadeSets.at(target),
                       frame.cascades.at(target).image, width, height);
      }
   }

   {
      const GpuProfiler::ScopedPass resolvePass(gpuProfiler, commandBuffer, frameIndex,
                                                "RC: Irradiance Resolve");
      for (const auto* outImg : {&frame.irradiance, &frame.irradianceDirX, &frame.irradianceDirY})
      {
         TransitionImage(commandBuffer, outImg->image, VK_IMAGE_LAYOUT_UNDEFINED,
                         VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_SHADER_READ_BIT,
                         VK_ACCESS_SHADER_WRITE_BIT,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                            | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
      }
      vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, resolvePipeline_);
      vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 1,
                              &frame.resolveSet, 0, nullptr);
      vkCmdPushConstants(commandBuffer, computeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                         sizeof(push), &push);
      vkCmdDispatch(commandBuffer, (layout_.width + 7u) / 8u, (layout_.height + 7u) / 8u, 1);
   }

   for (const auto* outImg : {&frame.irradianceDirX, &frame.irradianceDirY})
   {
      TransitionImage(commandBuffer, outImg->image, VK_IMAGE_LAYOUT_GENERAL,
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_WRITE_BIT,
                      VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                      VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
   }

   if (lighting.bounce > 0.001f)
   {
      TransitionImage(commandBuffer, frame.irradiance.image, VK_IMAGE_LAYOUT_GENERAL,
                      VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_SHADER_WRITE_BIT,
                      VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                      VK_PIPELINE_STAGE_TRANSFER_BIT);
      TransitionImage(commandBuffer, historyIrradiance_.image,
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_ACCESS_SHADER_READ_BIT,
                      VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                      VK_PIPELINE_STAGE_TRANSFER_BIT);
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
      TransitionImage(commandBuffer, frame.irradiance.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_READ_BIT,
                      VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                      VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
      TransitionImage(commandBuffer, historyIrradiance_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                      VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                      VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
      prevViewProj_ = viewProj;
      prevCoverageScale_ = coverageScale;
      prevUvOffset_ = capture.uvOffset;
      hasHistory_ = true;
   }
   else
   {
      TransitionImage(commandBuffer, frame.irradiance.image, VK_IMAGE_LAYOUT_GENERAL,
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_WRITE_BIT,
                      VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                      VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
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
      vkDestroyFramebuffer(Data::vk_device, frame.framebuffer, nullptr);
      DestroyImage(frame.scene);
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
   }
   for (auto* const pipeline :
        {scenePipeline_, distancePipeline_, sdfPipeline_, cascadePipeline_, resolvePipeline_})
   {
      vkDestroyPipeline(Data::vk_device, pipeline, nullptr);
   }
   vkDestroyPipelineLayout(Data::vk_device, sceneLayout_, nullptr);
   vkDestroyPipelineLayout(Data::vk_device, computeLayout_, nullptr);
   vkDestroyDescriptorSetLayout(Data::vk_device, historySetLayout_, nullptr);
   vkDestroyDescriptorSetLayout(Data::vk_device, computeSetLayout_, nullptr);
   vkDestroyRenderPass(Data::vk_device, scenePass_, nullptr);
   vkDestroySampler(Data::vk_device, sampler_, nullptr);
   vkDestroySampler(Data::vk_device, linearSampler_, nullptr);
   *this = {};
}

} // namespace looper::renderer
