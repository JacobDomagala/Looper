#include "shader.hpp"
#include "logger/logger.hpp"
#include "renderer.hpp"
#include "texture.hpp"
#include "utils/assert.hpp"
#include "utils/file_manager.hpp"
#include "vulkan_common.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace looper::renderer {

VkShaderModule
VulkanShader::CreateShaderModule(VkDevice device, std::string_view shaderFile)
{
   const auto bytes = FileManager::ReadBinaryFile(SHADERS_DIR / shaderFile);
   utils::Assert(!bytes.empty() && (bytes.size() % sizeof(uint32_t) == 0U),
                 "Invalid SPIR-V shader bytecode!");

   // Copy to aligned uint32_t storage because std::vector<char> does not guarantee 4-byte alignment.
   std::vector< uint32_t > words(bytes.size() / sizeof(uint32_t));
   memcpy(words.data(), bytes.data(), bytes.size());

   VkShaderModuleCreateInfo createInfo = {};
   createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
   createInfo.codeSize = bytes.size();
   createInfo.pCode = words.data();

   VkShaderModule shaderModule = VK_NULL_HANDLE;
   vk_check_error(vkCreateShaderModule(device, &createInfo, nullptr, &shaderModule),
                  "Failed to create shader module!");

   return shaderModule;
}

std::pair< VertexShaderInfo, FragmentShaderInfo >
VulkanShader::CreateShader(VkDevice device, std::string_view vertex, std::string_view fragment)
{
   auto* vertShaderModule = CreateShaderModule(device, vertex);
   auto* fragShaderModule = CreateShaderModule(device, fragment);

   VkPipelineShaderStageCreateInfo const vertShaderStageInfo = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
      .pNext = {},
      .flags = {},
      .stage = VK_SHADER_STAGE_VERTEX_BIT,
      .module = vertShaderModule,
      .pName = "main",
      .pSpecializationInfo = {},
   };

   VkPipelineShaderStageCreateInfo const fragShaderStageInfo = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
      .pNext = {},
      .flags = {},
      .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
      .module = fragShaderModule,
      .pName = "main",
      .pSpecializationInfo = {},
   };

   return {{.device = device, .shaderInfo = vertShaderStageInfo},
           {.device = device, .shaderInfo = fragShaderStageInfo}};
}

///////////////////////////////////////////////////////////////////
///////////////////////    QUAD SHADER      ///////////////////////
///////////////////////////////////////////////////////////////////
void
QuadShader::CreateDescriptorPool()
{
   auto& renderData = Data::renderData_.at(GetCurrentlyBoundType());

   std::array< VkDescriptorPoolSize, 3 > poolSizes{};
   poolSizes.at(0).type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
   poolSizes.at(0).descriptorCount = MAX_FRAMES_IN_FLIGHT;
   poolSizes.at(1).type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   poolSizes.at(1).descriptorCount = MAX_FRAMES_IN_FLIGHT * (MAX_NUM_TEXTURES + 5);
   poolSizes.at(2).type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   poolSizes.at(2).descriptorCount = MAX_FRAMES_IN_FLIGHT;

   VkDescriptorPoolCreateInfo poolInfo = {};
   poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
   poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
   poolInfo.poolSizeCount = static_cast< uint32_t >(poolSizes.size());
   poolInfo.pPoolSizes = poolSizes.data();
   poolInfo.maxSets = MAX_FRAMES_IN_FLIGHT;

   vk_check_error(
      vkCreateDescriptorPool(Data::vk_device, &poolInfo, nullptr, &renderData.descriptorPool),
      "Failed to create descriptor pool!");
}

void
QuadShader::CreateDescriptorSetLayout()
{
   VkDescriptorSetLayoutBinding uboLayoutBinding = {};
   uboLayoutBinding.binding = 0;
   uboLayoutBinding.descriptorCount = 1;
   uboLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
   uboLayoutBinding.pImmutableSamplers = nullptr;
   uboLayoutBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

   VkDescriptorSetLayoutBinding perInstanceBinding = {};
   perInstanceBinding.binding = 1;
   perInstanceBinding.descriptorCount = 1;
   perInstanceBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   perInstanceBinding.pImmutableSamplers = nullptr;
   perInstanceBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

   VkDescriptorSetLayoutBinding texturesLayoutBinding = {};
   texturesLayoutBinding.binding = 2;
   texturesLayoutBinding.descriptorCount = MAX_NUM_TEXTURES;
   texturesLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   texturesLayoutBinding.pImmutableSamplers = nullptr;
   texturesLayoutBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

   VkDescriptorSetLayoutBinding irradianceBinding = {};
   irradianceBinding.binding = 3;
   irradianceBinding.descriptorCount = 1;
   irradianceBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   irradianceBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

   VkDescriptorSetLayoutBinding irradianceDirXBinding = {};
   irradianceDirXBinding.binding = 4;
   irradianceDirXBinding.descriptorCount = 1;
   irradianceDirXBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   irradianceDirXBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

   VkDescriptorSetLayoutBinding irradianceDirYBinding = {};
   irradianceDirYBinding.binding = 5;
   irradianceDirYBinding.descriptorCount = 1;
   irradianceDirYBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   irradianceDirYBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

   VkDescriptorSetLayoutBinding fogVisibilityBinding = {};
   fogVisibilityBinding.binding = 6;
   fogVisibilityBinding.descriptorCount = 1;
   fogVisibilityBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   fogVisibilityBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

   VkDescriptorSetLayoutBinding fogExploredBinding = {};
   fogExploredBinding.binding = 7;
   fogExploredBinding.descriptorCount = 1;
   fogExploredBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   fogExploredBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

   auto bindings = std::to_array< VkDescriptorSetLayoutBinding >(
      {uboLayoutBinding, perInstanceBinding, texturesLayoutBinding, irradianceBinding,
       irradianceDirXBinding, irradianceDirYBinding, fogVisibilityBinding, fogExploredBinding});

   const std::array< VkDescriptorBindingFlags, 8 > bindingFlags = {
      0U,
      0U,
      VkDescriptorBindingFlags{VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT}
         | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT,
      0U,
      0U,
      0U,
      0U,
      0U,
   };

   VkDescriptorSetLayoutBindingFlagsCreateInfo bindingFlagsInfo = {};
   bindingFlagsInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
   bindingFlagsInfo.bindingCount = static_cast< uint32_t >(bindingFlags.size());
   bindingFlagsInfo.pBindingFlags = bindingFlags.data();

   VkDescriptorSetLayoutCreateInfo layoutInfo = {};
   layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
   layoutInfo.pNext = &bindingFlagsInfo;
   layoutInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
   layoutInfo.bindingCount = static_cast< uint32_t >(bindings.size());
   layoutInfo.pBindings = bindings.data();

   auto& renderData = Data::renderData_.at(GetCurrentlyBoundType());

   vk_check_error(vkCreateDescriptorSetLayout(Data::vk_device, &layoutInfo, nullptr,
                                              &renderData.descriptorSetLayout),
                  "Failed to create descriptor set layout!");
}

void
QuadShader::CreateDescriptorSets()
{
   auto& renderData = Data::renderData_.at(GetCurrentlyBoundType());
   const auto size = MAX_FRAMES_IN_FLIGHT;
   std::vector< VkDescriptorSetLayout > layouts(size, renderData.descriptorSetLayout);

   VkDescriptorSetAllocateInfo allocInfo = {};
   allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
   allocInfo.descriptorPool = renderData.descriptorPool;
   allocInfo.descriptorSetCount = size;
   allocInfo.pSetLayouts = layouts.data();

   renderData.descriptorSets.resize(size);
   vk_check_error(
      vkAllocateDescriptorSets(Data::vk_device, &allocInfo, renderData.descriptorSets.data()),
      "Failed to allocate descriptor sets!");
}


void
QuadShader::UpdateDescriptorSet(uint32_t frame)
{
   auto& renderData = renderer::Data::renderData_.at(GetCurrentlyBoundType());
   if (frame >= renderData.descriptorSets.size() || frame >= renderData.uniformBuffers.size()
       || renderData.descriptorSets.at(frame) == VK_NULL_HANDLE
       || renderData.uniformBuffers.at(frame).buffer_ == VK_NULL_HANDLE
       || renderData.ssbo.at(frame).buffer_ == VK_NULL_HANDLE)
   {
      return;
   }

   const auto& viewAndSamplers = TextureLibrary::GetViewSamplerPairs();
   if (viewAndSamplers.empty())
   {
      return;
   }

   utils::Assert(viewAndSamplers.size() <= MAX_NUM_TEXTURES,
                 "Loaded texture count exceeds MAX_NUM_TEXTURES!");

   std::vector< VkDescriptorImageInfo > descriptorImageInfos(viewAndSamplers.size(),
                                                             VkDescriptorImageInfo{});

   std::ranges::transform(descriptorImageInfos, viewAndSamplers, descriptorImageInfos.begin(),
                          [](auto& descriptorInfo, const auto& viewAndSampler) {
                             descriptorInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                             descriptorInfo.imageView = viewAndSampler.first;
                             descriptorInfo.sampler = viewAndSampler.second;

                             return descriptorInfo;
                          });

   VkDescriptorBufferInfo bufferInfo{};
   bufferInfo.buffer = renderData.uniformBuffers.at(frame).buffer_;
   bufferInfo.offset = 0;
   bufferInfo.range = sizeof(UniformBufferObject);

   VkDescriptorBufferInfo instanceBufferInfo = {};
   instanceBufferInfo.buffer = renderData.ssbo.at(frame).buffer_;
   instanceBufferInfo.offset = 0;
   instanceBufferInfo.range = renderData.ssbo.at(frame).bufferSize_;

   const auto irradianceInfo = renderData.radianceCascades.GetIrradiance(frame);
   const auto irradianceDirXInfo = renderData.radianceCascades.GetIrradianceDirX(frame);
   const auto irradianceDirYInfo = renderData.radianceCascades.GetIrradianceDirY(frame);
   const auto fogVisibilityInfo = renderData.fogOfWarPass.GetVisibility(frame);
   const auto fogExploredInfo = renderData.fogOfWarPass.GetExplored();
   std::array< VkWriteDescriptorSet, 8 > descriptorWrites = {};

   descriptorWrites.at(0).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
   descriptorWrites.at(0).dstSet = renderData.descriptorSets.at(frame);
   descriptorWrites.at(0).dstBinding = 0;
   descriptorWrites.at(0).dstArrayElement = 0;
   descriptorWrites.at(0).descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
   descriptorWrites.at(0).descriptorCount = 1;
   descriptorWrites.at(0).pBufferInfo = &bufferInfo;

   descriptorWrites.at(1).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
   descriptorWrites.at(1).dstSet = renderData.descriptorSets.at(frame);
   descriptorWrites.at(1).dstBinding = 1;
   descriptorWrites.at(1).dstArrayElement = 0;
   descriptorWrites.at(1).descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   descriptorWrites.at(1).descriptorCount = 1;
   descriptorWrites.at(1).pBufferInfo = &instanceBufferInfo;

   descriptorWrites.at(2).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
   descriptorWrites.at(2).dstSet = renderData.descriptorSets.at(frame);
   descriptorWrites.at(2).dstBinding = 2;
   descriptorWrites.at(2).dstArrayElement = 0;
   descriptorWrites.at(2).descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   descriptorWrites.at(2).descriptorCount = static_cast< uint32_t >(viewAndSamplers.size());
   descriptorWrites.at(2).pImageInfo = descriptorImageInfos.data();

   descriptorWrites.at(3).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
   descriptorWrites.at(3).dstSet = renderData.descriptorSets.at(frame);
   descriptorWrites.at(3).dstBinding = 3;
   descriptorWrites.at(3).descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   descriptorWrites.at(3).descriptorCount = 1;
   descriptorWrites.at(3).pImageInfo = &irradianceInfo;

   descriptorWrites.at(4).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
   descriptorWrites.at(4).dstSet = renderData.descriptorSets.at(frame);
   descriptorWrites.at(4).dstBinding = 4;
   descriptorWrites.at(4).descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   descriptorWrites.at(4).descriptorCount = 1;
   descriptorWrites.at(4).pImageInfo = &irradianceDirXInfo;

   descriptorWrites.at(5).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
   descriptorWrites.at(5).dstSet = renderData.descriptorSets.at(frame);
   descriptorWrites.at(5).dstBinding = 5;
   descriptorWrites.at(5).descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   descriptorWrites.at(5).descriptorCount = 1;
   descriptorWrites.at(5).pImageInfo = &irradianceDirYInfo;

   descriptorWrites.at(6).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
   descriptorWrites.at(6).dstSet = renderData.descriptorSets.at(frame);
   descriptorWrites.at(6).dstBinding = 6;
   descriptorWrites.at(6).descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   descriptorWrites.at(6).descriptorCount = 1;
   descriptorWrites.at(6).pImageInfo = &fogVisibilityInfo;

   descriptorWrites.at(7).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
   descriptorWrites.at(7).dstSet = renderData.descriptorSets.at(frame);
   descriptorWrites.at(7).dstBinding = 7;
   descriptorWrites.at(7).descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   descriptorWrites.at(7).descriptorCount = 1;
   descriptorWrites.at(7).pImageInfo = &fogExploredInfo;

   vkUpdateDescriptorSets(Data::vk_device, static_cast< uint32_t >(descriptorWrites.size()),
                          descriptorWrites.data(), 0, nullptr);
   renderData.descriptorDirty.at(frame) = false;
}

void
QuadShader::UpdateDescriptorSets()
{
   for (uint32_t frame = 0; frame < MAX_FRAMES_IN_FLIGHT; ++frame)
   {
      WaitForFence(frame);
      UpdateDescriptorSet(frame);
   }
}

} // namespace looper::renderer
