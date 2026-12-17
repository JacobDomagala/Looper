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
   poolSizes.at(1).descriptorCount = MAX_FRAMES_IN_FLIGHT * (MAX_NUM_TEXTURES + 3);
   poolSizes.at(2).type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   poolSizes.at(2).descriptorCount = MAX_FRAMES_IN_FLIGHT;

   VkDescriptorPoolCreateInfo poolInfo = {};
   poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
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

   auto bindings = std::to_array< VkDescriptorSetLayoutBinding >(
      {uboLayoutBinding, perInstanceBinding, texturesLayoutBinding, irradianceBinding,
       irradianceDirXBinding, irradianceDirYBinding});

   VkDescriptorSetLayoutCreateInfo layoutInfo = {};
   layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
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

   // Explicit copy
   auto viewAndSamplers = TextureLibrary::GetViewSamplerPairs();
   if (viewAndSamplers.empty())
   {
      return;
   }

   // Fill all MAX_NUM_TEXTURES ImageViews
   for (size_t i = viewAndSamplers.size(); i < MAX_NUM_TEXTURES; ++i)
   {
      viewAndSamplers.push_back(viewAndSamplers.front());
   }

   std::vector< VkDescriptorImageInfo > descriptorImageInfos(viewAndSamplers.size(),
                                                             VkDescriptorImageInfo{});

   std::ranges::transform(descriptorImageInfos, viewAndSamplers, descriptorImageInfos.begin(),
                          [](auto& descriptoInfo, const auto& viewAndSampler) {
                             descriptoInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                             descriptoInfo.imageView = viewAndSampler.first;
                             descriptoInfo.sampler = viewAndSampler.second;

                             return descriptoInfo;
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
   std::array< VkWriteDescriptorSet, 6 > descriptorWrites = {};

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

///////////////////////////////////////////////////////////////////
///////////////////////    LINE SHADER      ///////////////////////
///////////////////////////////////////////////////////////////////

void
LineShader::CreateDescriptorPool()
{
   const auto& renderData = Data::renderData_.at(GetCurrentlyBoundType());
   std::array< VkDescriptorPoolSize, 1 > poolSizes{};
   poolSizes.at(0).type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
   poolSizes.at(0).descriptorCount = static_cast< uint32_t >(renderData.swapChainImages.size());

   VkDescriptorPoolCreateInfo poolInfo = {};
   poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
   poolInfo.poolSizeCount = static_cast< uint32_t >(poolSizes.size());
   poolInfo.pPoolSizes = poolSizes.data();
   poolInfo.maxSets = static_cast< uint32_t >(renderData.swapChainImages.size());

   vk_check_error(
      vkCreateDescriptorPool(Data::vk_device, &poolInfo, nullptr, &EditorData::lineDescriptorPool),
      "Failed to create line descriptor pool!");
}

void
LineShader::CreateDescriptorSetLayout()
{
   VkDescriptorSetLayoutBinding uboLayoutBinding = {};
   uboLayoutBinding.binding = 0;
   uboLayoutBinding.descriptorCount = 1;
   uboLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
   uboLayoutBinding.pImmutableSamplers = nullptr;
   uboLayoutBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

   std::array< VkDescriptorSetLayoutBinding, 1 > bindings = {uboLayoutBinding};

   VkDescriptorSetLayoutCreateInfo lineLayoutInfo = {};
   lineLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
   lineLayoutInfo.bindingCount = 1;
   lineLayoutInfo.pBindings = bindings.data();

   vk_check_error(vkCreateDescriptorSetLayout(Data::vk_device, &lineLayoutInfo, nullptr,
                                              &EditorData::lineDescriptorSetLayout_),
                  "Failed to create line descriptor set layout!");
}

void
LineShader::CreateDescriptorSets()
{
   const auto& renderData = Data::renderData_.at(GetCurrentlyBoundType());

   const auto size = MAX_FRAMES_IN_FLIGHT;
   std::vector< VkDescriptorSetLayout > layouts(size, EditorData::lineDescriptorSetLayout_);

   VkDescriptorSetAllocateInfo allocInfo = {};
   allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
   allocInfo.descriptorPool = EditorData::lineDescriptorPool;
   allocInfo.descriptorSetCount = static_cast< uint32_t >(size);
   allocInfo.pSetLayouts = layouts.data();

   EditorData::lineDescriptorSets_.resize(size);
   vk_check_error(
      vkAllocateDescriptorSets(Data::vk_device, &allocInfo, EditorData::lineDescriptorSets_.data()),
      "Failed to allocate descriptor sets!");

   for (size_t i = 0; i < size; i++)
   {
      VkDescriptorBufferInfo bufferInfo{};
      bufferInfo.buffer = renderData.uniformBuffers.at(i).buffer_;
      bufferInfo.offset = 0;
      bufferInfo.range = sizeof(UniformBufferObject);

      std::array< VkWriteDescriptorSet, 1 > descriptorWrites = {};

      descriptorWrites.at(0).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      descriptorWrites.at(0).dstSet = EditorData::lineDescriptorSets_.at(i);
      descriptorWrites.at(0).dstBinding = 0;
      descriptorWrites.at(0).dstArrayElement = 0;
      descriptorWrites.at(0).descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
      descriptorWrites.at(0).descriptorCount = 1;
      descriptorWrites.at(0).pBufferInfo = &bufferInfo;

      vkUpdateDescriptorSets(Data::vk_device, static_cast< uint32_t >(descriptorWrites.size()),
                             descriptorWrites.data(), 0, nullptr);
   }
}

} // namespace looper::renderer
