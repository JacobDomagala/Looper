#pragma once

#include "shader.hpp"
#include "vulkan_common.hpp"

#include <array>
#include <span>
#include <string_view>
#include <vector>
#include <vulkan/vulkan.h>

namespace looper::renderer {

class GraphicsPipelineBuilder
{
 public:
   GraphicsPipelineBuilder() : dynamicStates_{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR}
   {
      inputAssembly_.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
      inputAssembly_.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
      inputAssembly_.primitiveRestartEnable = VK_FALSE;

      rasterizer_.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
      rasterizer_.depthClampEnable = VK_FALSE;
      rasterizer_.rasterizerDiscardEnable = VK_FALSE;
      rasterizer_.polygonMode = VK_POLYGON_MODE_FILL;
      rasterizer_.cullMode = VK_CULL_MODE_NONE;
      rasterizer_.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
      rasterizer_.depthBiasEnable = VK_FALSE;
      rasterizer_.lineWidth = 1.0f;

      multisampling_.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
      multisampling_.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
      multisampling_.sampleShadingEnable = VK_FALSE;

      depthStencil_.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
      depthStencil_.depthTestEnable = VK_FALSE;
      depthStencil_.depthWriteEnable = VK_FALSE;
      depthStencil_.depthCompareOp = VK_COMPARE_OP_ALWAYS;
      depthStencil_.depthBoundsTestEnable = VK_FALSE;
      depthStencil_.stencilTestEnable = VK_FALSE;

      VkPipelineColorBlendAttachmentState defaultBlend = {};
      defaultBlend.colorWriteMask = VkColorComponentFlags{VK_COLOR_COMPONENT_R_BIT}
                                    | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT
                                    | VK_COLOR_COMPONENT_A_BIT;
      defaultBlend.blendEnable = VK_FALSE;
      colorBlendAttachments_.push_back(defaultBlend);
      colorFormats_.push_back(VK_FORMAT_UNDEFINED);
   }

   GraphicsPipelineBuilder&
   SetShaders(std::string_view vertexShader, std::string_view fragmentShader)
   {
      vertexShader_ = vertexShader;
      fragmentShader_ = fragmentShader;
      return *this;
   }

   GraphicsPipelineBuilder&
   SetVertexInput(const VkVertexInputBindingDescription& binding,
                  std::span< const VkVertexInputAttributeDescription > attributes)
   {
      vertexBindings_ = {binding};
      vertexAttributes_.assign(attributes.begin(), attributes.end());
      return *this;
   }

   GraphicsPipelineBuilder&
   SetTopology(VkPrimitiveTopology topology)
   {
      inputAssembly_.topology = topology;
      return *this;
   }

   GraphicsPipelineBuilder&
   SetRasterizer(VkCullModeFlags cullMode, VkFrontFace frontFace)
   {
      rasterizer_.cullMode = cullMode;
      rasterizer_.frontFace = frontFace;
      return *this;
   }

   GraphicsPipelineBuilder&
   SetLineWidth(float lineWidth)
   {
      rasterizer_.lineWidth = lineWidth;
      return *this;
   }

   GraphicsPipelineBuilder&
   SetMultisampling(VkSampleCountFlagBits samples)
   {
      multisampling_.rasterizationSamples = samples;
      return *this;
   }

   GraphicsPipelineBuilder&
   SetDepthTest(bool enableTest, bool enableWrite,
                VkCompareOp compareOp = VK_COMPARE_OP_LESS_OR_EQUAL)
   {
      depthStencil_.depthTestEnable = enableTest ? VK_TRUE : VK_FALSE;
      depthStencil_.depthWriteEnable = enableWrite ? VK_TRUE : VK_FALSE;
      depthStencil_.depthCompareOp = compareOp;
      return *this;
   }

   GraphicsPipelineBuilder&
   SetAlphaBlend(VkBlendFactor srcColor = VK_BLEND_FACTOR_SRC_ALPHA,
                 VkBlendFactor dstColor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                 VkBlendFactor srcAlpha = VK_BLEND_FACTOR_ONE,
                 VkBlendFactor dstAlpha = VK_BLEND_FACTOR_ZERO)
   {
      auto& attachment = colorBlendAttachments_.at(0);
      attachment.blendEnable = VK_TRUE;
      attachment.srcColorBlendFactor = srcColor;
      attachment.dstColorBlendFactor = dstColor;
      attachment.colorBlendOp = VK_BLEND_OP_ADD;
      attachment.srcAlphaBlendFactor = srcAlpha;
      attachment.dstAlphaBlendFactor = dstAlpha;
      attachment.alphaBlendOp = VK_BLEND_OP_ADD;
      return *this;
   }

   GraphicsPipelineBuilder&
   SetBlendDisabled()
   {
      colorBlendAttachments_.at(0).blendEnable = VK_FALSE;
      return *this;
   }

   GraphicsPipelineBuilder&
   AddColorAttachment(VkFormat format, const VkPipelineColorBlendAttachmentState& blendState)
   {
      colorFormats_.push_back(format);
      colorBlendAttachments_.push_back(blendState);
      return *this;
   }

   GraphicsPipelineBuilder&
   AddDynamicState(VkDynamicState state)
   {
      dynamicStates_.push_back(state);
      return *this;
   }

   GraphicsPipelineBuilder&
   SetColorFormat(VkFormat format)
   {
      colorFormats_.at(0) = format;
      return *this;
   }

   GraphicsPipelineBuilder&
   SetDepthFormat(VkFormat format)
   {
      depthFormat_ = format;
      return *this;
   }

   GraphicsPipelineBuilder&
   SetLayout(VkPipelineLayout layout)
   {
      layout_ = layout;
      return *this;
   }

   [[nodiscard]] VkPipeline
   Build(VkDevice device, VkPipelineCache cache = VK_NULL_HANDLE) const
   {
      auto [vertexInfo, fragmentInfo] =
         VulkanShader::CreateShader(device, vertexShader_, fragmentShader_);
      const std::array< VkPipelineShaderStageCreateInfo, 2 > shaderStages = {
         vertexInfo.shaderInfo,
         fragmentInfo.shaderInfo,
      };

      VkPipelineVertexInputStateCreateInfo vertexInput = {};
      vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
      vertexInput.vertexBindingDescriptionCount = static_cast< uint32_t >(vertexBindings_.size());
      vertexInput.pVertexBindingDescriptions = vertexBindings_.data();
      vertexInput.vertexAttributeDescriptionCount =
         static_cast< uint32_t >(vertexAttributes_.size());
      vertexInput.pVertexAttributeDescriptions = vertexAttributes_.data();

      VkPipelineViewportStateCreateInfo viewportState = {};
      viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
      viewportState.viewportCount = 1;
      viewportState.scissorCount = 1;

      VkPipelineColorBlendStateCreateInfo colorBlending = {};
      colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
      colorBlending.logicOpEnable = VK_FALSE;
      colorBlending.logicOp = VK_LOGIC_OP_COPY;
      colorBlending.attachmentCount = static_cast< uint32_t >(colorBlendAttachments_.size());
      colorBlending.pAttachments = colorBlendAttachments_.data();

      VkPipelineDynamicStateCreateInfo dynamicState = {};
      dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
      dynamicState.dynamicStateCount = static_cast< uint32_t >(dynamicStates_.size());
      dynamicState.pDynamicStates = dynamicStates_.data();

      VkPipelineRenderingCreateInfo renderingInfo = {};
      renderingInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
      renderingInfo.colorAttachmentCount = static_cast< uint32_t >(colorFormats_.size());
      renderingInfo.pColorAttachmentFormats = colorFormats_.data();
      renderingInfo.depthAttachmentFormat = depthFormat_;

      VkGraphicsPipelineCreateInfo pipelineInfo = {};
      pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
      pipelineInfo.pNext = &renderingInfo;
      pipelineInfo.stageCount = static_cast< uint32_t >(shaderStages.size());
      pipelineInfo.pStages = shaderStages.data();
      pipelineInfo.pVertexInputState = &vertexInput;
      pipelineInfo.pInputAssemblyState = &inputAssembly_;
      pipelineInfo.pViewportState = &viewportState;
      pipelineInfo.pRasterizationState = &rasterizer_;
      pipelineInfo.pMultisampleState = &multisampling_;
      pipelineInfo.pDepthStencilState = &depthStencil_;
      pipelineInfo.pColorBlendState = &colorBlending;
      pipelineInfo.pDynamicState = &dynamicState;
      pipelineInfo.layout = layout_;
      pipelineInfo.renderPass = VK_NULL_HANDLE;
      pipelineInfo.basePipelineHandle = VK_NULL_HANDLE;
      pipelineInfo.basePipelineIndex = -1;

      VkPipeline pipeline = VK_NULL_HANDLE;
      const VkResult result =
         vkCreateGraphicsPipelines(device, cache, 1, &pipelineInfo, nullptr, &pipeline);

      vertexInfo.Destroy();
      fragmentInfo.Destroy();

      vk_check_error(result, "Failed to create graphics pipeline!");
      return pipeline;
   }

 private:
   std::string_view vertexShader_;
   std::string_view fragmentShader_;
   std::vector< VkVertexInputBindingDescription > vertexBindings_;
   std::vector< VkVertexInputAttributeDescription > vertexAttributes_;
   VkPipelineInputAssemblyStateCreateInfo inputAssembly_ = {};
   VkPipelineRasterizationStateCreateInfo rasterizer_ = {};
   VkPipelineMultisampleStateCreateInfo multisampling_ = {};
   VkPipelineDepthStencilStateCreateInfo depthStencil_ = {};
   std::vector< VkPipelineColorBlendAttachmentState > colorBlendAttachments_;
   std::vector< VkDynamicState > dynamicStates_;
   std::vector< VkFormat > colorFormats_;
   VkFormat depthFormat_ = VK_FORMAT_UNDEFINED;
   VkPipelineLayout layout_ = VK_NULL_HANDLE;
};

} // namespace looper::renderer
