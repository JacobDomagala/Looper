#pragma once

#include <glm/glm.hpp>
#include <vulkan/vulkan.h>

#include <string_view>
#include <utility>

namespace looper::renderer {

struct ShaderInfoWrapper
{
   /*
    * This should be called after the pipeline is created
    */
   void
   Destroy() const
   {
      vkDestroyShaderModule(device, shaderInfo.module, nullptr);
   }

   VkDevice device = {};
   VkPipelineShaderStageCreateInfo shaderInfo = {};
};

using VertexShaderInfo = ShaderInfoWrapper;
using FragmentShaderInfo = ShaderInfoWrapper;

struct VulkanShader
{
   static VkShaderModule
   CreateShaderModule(VkDevice device, std::string_view shaderFile);

   static std::pair< VertexShaderInfo, FragmentShaderInfo >
   CreateShader(VkDevice device, std::string_view vertex, std::string_view fragment);
};

struct QuadShader
{
   static constexpr bool HAS_PUSHCONSTANTS = false;
   static constexpr bool HAS_DESCRIPTORS = true;
   static constexpr VkShaderStageFlags SHADER_STAGE_FLAGS = 0;
   static constexpr VkPrimitiveTopology TOPOLOGY = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

   struct PushConstants
   {
   };

   static void
   CreateDescriptorPool();

   static void
   CreateDescriptorSetLayout();

   static void
   CreateDescriptorSets();

   static void
   UpdateDescriptorSets();

   static void
   UpdateDescriptorSet(uint32_t frame);
};

struct LineShader
{
   static constexpr bool HAS_PUSHCONSTANTS = true;
   static constexpr bool HAS_DESCRIPTORS = false;
   static constexpr VkShaderStageFlags SHADER_STAGE_FLAGS =
      VkShaderStageFlags{VK_SHADER_STAGE_VERTEX_BIT} | VK_SHADER_STAGE_FRAGMENT_BIT;
   static constexpr VkPrimitiveTopology TOPOLOGY = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;

   struct PushConstants
   {
      glm::mat4 viewProj = glm::mat4(1.0f);
      glm::vec4 color = {};
   };
};

} // namespace looper::renderer
