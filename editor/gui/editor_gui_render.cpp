#include "animatable.hpp"
#include "editor.hpp"
#include "editor_gui.hpp"
#include "game_object.hpp"
#include "helpers.hpp"
#include "icons.hpp"
#include "renderer/pipeline_builder.hpp"
#include "renderer/renderer.hpp"
#include "renderer/shader.hpp"
#include "renderer/texture.hpp"
#include "renderer/types.hpp"
#include "renderer/vulkan_common.hpp"
#include "time/scoped_timer.hpp"
#include "types.hpp"
#include "utils/file_manager.hpp"

#include <GLFW/glfw3.h>
#include <fmt/format.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdint>


namespace looper {

void
EditorGUI::UpdateBuffers()
{
   ImDrawData const* imDrawData = ImGui::GetDrawData();

   // Update buffers only if vertex or index count has been changed compared to current buffer size
   if (!imDrawData or !imDrawData->TotalVtxCount or !imDrawData->TotalIdxCount)
   {
      return;
   }

   const auto currentFrame = renderer::Data::currentFrame_;

   // Vertex buffer (grow geometrically so UI changes do not recreate every few vertices)
   auto& vertexBuffer = renderer::EditorData::vertexBuffer_.at(currentFrame);
   auto& vertexCount = renderer::EditorData::vertexCount_.at(currentFrame);
   if ((vertexBuffer.buffer_ == VK_NULL_HANDLE) || (vertexCount < imDrawData->TotalVtxCount))
   {
      if (vertexBuffer.buffer_ != VK_NULL_HANDLE)
      {
         vertexBuffer.Unmap();
         vertexBuffer.Destroy();
      }

      const int32_t newVertexCapacity =
         std::max< int32_t >((imDrawData->TotalVtxCount * 3) / 2, 4096);
      const VkDeviceSize vertexBufferSize =
         static_cast< VkDeviceSize >(newVertexCapacity) * sizeof(ImDrawVert);
      vertexBuffer = renderer::Buffer::CreateBuffer(
         vertexBufferSize, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
      vertexCount = newVertexCapacity;
      vertexBuffer.Map();
   }

   // Index buffer
   auto& indexBuffer = renderer::EditorData::indexBuffer_.at(currentFrame);
   auto& indexCount = renderer::EditorData::indexCount_.at(currentFrame);
   if ((indexBuffer.buffer_ == VK_NULL_HANDLE) || (indexCount < imDrawData->TotalIdxCount))
   {
      if (indexBuffer.buffer_ != VK_NULL_HANDLE)
      {
         indexBuffer.Unmap();
         indexBuffer.Destroy();
      }

      const int32_t newIndexCapacity =
         std::max< int32_t >((imDrawData->TotalIdxCount * 3) / 2, 8192);
      const VkDeviceSize indexBufferSize =
         static_cast< VkDeviceSize >(newIndexCapacity) * sizeof(ImDrawIdx);
      indexBuffer = renderer::Buffer::CreateBuffer(
         indexBufferSize, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
      indexCount = newIndexCapacity;
      indexBuffer.Map();
   }

   // Upload data
   auto* vtxDst = static_cast< ImDrawVert* >(vertexBuffer.mappedMemory_);
   auto* idxDst = static_cast< ImDrawIdx* >(indexBuffer.mappedMemory_);

   for (const ImDrawList* cmd_list : imDrawData->CmdLists)
   {
      memcpy(vtxDst, cmd_list->VtxBuffer.Data,
             static_cast< size_t >(cmd_list->VtxBuffer.Size) * sizeof(ImDrawVert));
      memcpy(idxDst, cmd_list->IdxBuffer.Data,
             static_cast< size_t >(cmd_list->IdxBuffer.Size) * sizeof(ImDrawIdx));
      vtxDst += cmd_list->VtxBuffer.Size;
      idxDst += cmd_list->IdxBuffer.Size;
   }
}

void
EditorGUI::Render(VkCommandBuffer commandBuffer)
{
   const time::ScopedTimer guiRender(&uiRenderTime);

   ImDrawData const* imDrawData = ImGui::GetDrawData();
   int32_t vertexOffset = 0;
   uint32_t indexOffset = 0;

   if (!imDrawData or !imDrawData->CmdListsCount)
   {
      return;
   }

   UpdateBuffers();

   const float fbWidth = imDrawData->DisplaySize.x * imDrawData->FramebufferScale.x;
   const float fbHeight = imDrawData->DisplaySize.y * imDrawData->FramebufferScale.y;
   if (fbWidth <= 0.0f || fbHeight <= 0.0f || imDrawData->DisplaySize.x <= 0.0f
       || imDrawData->DisplaySize.y <= 0.0f)
   {
      return;
   }

   const auto currentFrame = renderer::Data::currentFrame_;

   vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                     renderer::EditorData::pipeline_);

   const VkViewport viewport = {
      .x = 0.0f,
      .y = 0.0f,
      .width = fbWidth,
      .height = fbHeight,
      .minDepth = 0.0f,
      .maxDepth = 1.0f,
   };
   vkCmdSetViewport(commandBuffer, 0, 1, &viewport);

   renderer::EditorData::pushConstant_.scale =
      glm::vec2(2.0f / imDrawData->DisplaySize.x, 2.0f / imDrawData->DisplaySize.y);
   renderer::EditorData::pushConstant_.translate = glm::vec2(
      -1.0f - (imDrawData->DisplayPos.x * renderer::EditorData::pushConstant_.scale.x),
      -1.0f - (imDrawData->DisplayPos.y * renderer::EditorData::pushConstant_.scale.y));
   vkCmdPushConstants(commandBuffer, renderer::EditorData::pipelineLayout_,
                      VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(renderer::PushConstBlock),
                      &renderer::EditorData::pushConstant_);

   std::array< VkDeviceSize, 1 > offsets = {0};
   vkCmdBindVertexBuffers(commandBuffer, 0, 1,
                          &renderer::EditorData::vertexBuffer_.at(currentFrame).buffer_,
                          offsets.data());
   vkCmdBindIndexBuffer(commandBuffer, renderer::EditorData::indexBuffer_.at(currentFrame).buffer_,
                        0, VK_INDEX_TYPE_UINT16);

   const ImVec2 clipOff = imDrawData->DisplayPos;
   const ImVec2 clipScale = imDrawData->FramebufferScale;

   VkDescriptorSet boundDescriptorSet = VK_NULL_HANDLE;
   for (const ImDrawList* cmd_list : imDrawData->CmdLists)
   {
      for (const ImDrawCmd& command : cmd_list->CmdBuffer)
      {
         const ImDrawCmd* pcmd = &command;
         ImVec2 clipMin((pcmd->ClipRect.x - clipOff.x) * clipScale.x,
                        (pcmd->ClipRect.y - clipOff.y) * clipScale.y);
         ImVec2 clipMax((pcmd->ClipRect.z - clipOff.x) * clipScale.x,
                        (pcmd->ClipRect.w - clipOff.y) * clipScale.y);
         clipMin.x = std::clamp(clipMin.x, 0.0f, fbWidth);
         clipMin.y = std::clamp(clipMin.y, 0.0f, fbHeight);
         clipMax.x = std::clamp(clipMax.x, 0.0f, fbWidth);
         clipMax.y = std::clamp(clipMax.y, 0.0f, fbHeight);
         if (clipMax.x <= clipMin.x || clipMax.y <= clipMin.y)
         {
            indexOffset += pcmd->ElemCount;
            continue;
         }

         VkRect2D scissorRect = {};
         scissorRect.offset.x = static_cast< int32_t >(clipMin.x);
         scissorRect.offset.y = static_cast< int32_t >(clipMin.y);
         scissorRect.extent.width = static_cast< uint32_t >(clipMax.x - clipMin.x);
         scissorRect.extent.height = static_cast< uint32_t >(clipMax.y - clipMin.y);
         vkCmdSetScissor(commandBuffer, 0, 1, &scissorRect);
         auto* const targetSet =
            static_cast< VkDescriptorSet >(pcmd->TextureId) != VK_NULL_HANDLE
               ? static_cast< VkDescriptorSet >(pcmd->TextureId)
               : renderer::EditorData::descriptorSet_;
         if (targetSet != boundDescriptorSet)
         {
            vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    renderer::EditorData::pipelineLayout_, 0, 1, &targetSet, 0,
                                    nullptr);
            boundDescriptorSet = targetSet;
         }

         vkCmdDrawIndexed(commandBuffer, pcmd->ElemCount, 1, indexOffset, vertexOffset, 0);
         indexOffset += pcmd->ElemCount;
      }
      vertexOffset += cmd_list->VtxBuffer.Size;
   }
}

void
EditorGUI::PrepareResources(float uiScale, float framebufferScale)
{
   auto& io = ImGui::GetIO();

   const auto fontFilename = (FONTS_DIR / "Roboto-Medium.ttf").string();

   const float clampedFbScale = std::max(framebufferScale, 1.0f);
   const float baseFontSize = std::max(std::round(16.0f * uiScale * clampedFbScale), 8.0f);
   io.Fonts->AddFontFromFileTTF(fontFilename.c_str(), baseFontSize);
   io.FontGlobalScale = 1.0f / clampedFbScale;

   // FontAwesome fonts need to have their sizes reduced by 2.0f/3.0f in order to align correctly
   const float iconFontSize = baseFontSize * 2.0f / 3.0f;

   // NOLINTNEXTLINE
   static constexpr std::array< ImWchar, 3 > icons_ranges = {ICON_MIN_FA, ICON_MAX_16_FA, 0};
   ImFontConfig icons_config;
   icons_config.MergeMode = true;
   icons_config.PixelSnapH = true;
   icons_config.GlyphMinAdvanceX = iconFontSize;

   io.Fonts->AddFontFromFileTTF((FONTS_DIR / FONT_ICON_FILE_NAME_FAS).string().c_str(),
                                iconFontSize, &icons_config, icons_ranges.data());
   // Create font texture
   unsigned char* fontData = nullptr;
   int32_t texWidth = 0;
   int32_t texHeight = 0;
   io.Fonts->GetTexDataAsRGBA32(&fontData, &texWidth, &texHeight);

   const auto image = renderer::Texture::CreateImage(
      static_cast< uint32_t >(texWidth), static_cast< uint32_t >(texHeight), 1,
      VK_SAMPLE_COUNT_1_BIT, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_TILING_OPTIMAL,
      VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   renderer::EditorData::fontImage_ = image.textureImage_;
   renderer::EditorData::fontAllocation_ = image.allocation_;

   renderer::EditorData::m_fontView = renderer::Texture::CreateImageView(
      renderer::EditorData::fontImage_, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, 1);

   renderer::Texture::TransitionImageLayout(renderer::EditorData::fontImage_,
                                            VK_IMAGE_LAYOUT_UNDEFINED,
                                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1);

   renderer::Texture::CopyBufferToImage(renderer::EditorData::fontImage_,
                                        static_cast< uint32_t >(texWidth),
                                        static_cast< uint32_t >(texHeight), fontData);

   renderer::Texture::TransitionImageLayout(renderer::EditorData::fontImage_,
                                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 1);

   // Font texture Sampler
   renderer::EditorData::sampler_ = renderer::Texture::CreateSampler();

   // Descriptor pool
   VkDescriptorPoolSize descriptorPoolSize{};
   descriptorPoolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   descriptorPoolSize.descriptorCount = 1;
   std::vector< VkDescriptorPoolSize > poolSizes = {descriptorPoolSize};

   VkDescriptorPoolCreateInfo descriptorPoolInfo{};
   descriptorPoolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
   descriptorPoolInfo.poolSizeCount = static_cast< uint32_t >(poolSizes.size());
   descriptorPoolInfo.pPoolSizes = poolSizes.data();
   descriptorPoolInfo.maxSets = renderer::MAX_NUM_TEXTURES;

   renderer::vk_check_error(vkCreateDescriptorPool(renderer::Data::vk_device, &descriptorPoolInfo,
                                                   nullptr, &renderer::EditorData::descriptorPool_),
                            "vkCreateDescriptorPool failed for UI setup!");

   // Descriptor set layout
   VkDescriptorSetLayoutBinding setLayoutBinding{};
   setLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   setLayoutBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
   setLayoutBinding.binding = 0;
   setLayoutBinding.descriptorCount = 1;

   std::vector< VkDescriptorSetLayoutBinding > setLayoutBindings = {setLayoutBinding};

   VkDescriptorSetLayoutCreateInfo descriptorSetLayoutCreateInfo{};
   descriptorSetLayoutCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
   descriptorSetLayoutCreateInfo.pBindings = setLayoutBindings.data();
   descriptorSetLayoutCreateInfo.bindingCount = static_cast< uint32_t >(setLayoutBindings.size());


   renderer::vk_check_error(
      vkCreateDescriptorSetLayout(renderer::Data::vk_device, &descriptorSetLayoutCreateInfo,
                                  nullptr, &renderer::EditorData::descriptorSetLayout_),
      "vkCreateDescriptorSetLayout failed for UI setup!");

   // Descriptor set
   VkDescriptorSetAllocateInfo descriptorSetAllocateInfo{};
   descriptorSetAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
   descriptorSetAllocateInfo.descriptorPool = renderer::EditorData::descriptorPool_;
   descriptorSetAllocateInfo.pSetLayouts = &renderer::EditorData::descriptorSetLayout_;
   descriptorSetAllocateInfo.descriptorSetCount = 1;


   renderer::vk_check_error(vkAllocateDescriptorSets(renderer::Data::vk_device,
                                                     &descriptorSetAllocateInfo,
                                                     &renderer::EditorData::descriptorSet_),
                            "vkAllocateDescriptorSets failed for UI setup!");

   VkDescriptorImageInfo descriptorImageInfo{};
   descriptorImageInfo.sampler = renderer::EditorData::sampler_;
   descriptorImageInfo.imageView = renderer::EditorData::m_fontView;
   descriptorImageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

   VkWriteDescriptorSet writeDescriptorSet{};
   writeDescriptorSet.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
   writeDescriptorSet.dstSet = renderer::EditorData::descriptorSet_;
   writeDescriptorSet.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   writeDescriptorSet.dstBinding = 0;
   writeDescriptorSet.pImageInfo = &descriptorImageInfo;
   writeDescriptorSet.descriptorCount = 1;

   std::vector< VkWriteDescriptorSet > writeDescriptorSets = {writeDescriptorSet};
   vkUpdateDescriptorSets(renderer::Data::vk_device,
                          static_cast< uint32_t >(writeDescriptorSets.size()),
                          writeDescriptorSets.data(), 0, nullptr);


   renderer::EditorData::vertexBuffer_.resize(renderer::MAX_FRAMES_IN_FLIGHT);
   renderer::EditorData::indexBuffer_.resize(renderer::MAX_FRAMES_IN_FLIGHT);
   renderer::EditorData::vertexCount_.resize(renderer::MAX_FRAMES_IN_FLIGHT);
   renderer::EditorData::indexCount_.resize(renderer::MAX_FRAMES_IN_FLIGHT);
}

void
EditorGUI::PreparePipeline()
{
   const auto& renderData = renderer::Data::renderData_.at(renderer::GetCurrentlyBoundType());

   VkPushConstantRange pushConstantRange{};
   pushConstantRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
   pushConstantRange.offset = 0;
   pushConstantRange.size = sizeof(renderer::PushConstBlock);

   VkPipelineLayoutCreateInfo pipelineLayoutCreateInfo{};
   pipelineLayoutCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   pipelineLayoutCreateInfo.setLayoutCount = 1;
   pipelineLayoutCreateInfo.pSetLayouts = &renderer::EditorData::descriptorSetLayout_;
   pipelineLayoutCreateInfo.pushConstantRangeCount = 1;
   pipelineLayoutCreateInfo.pPushConstantRanges = &pushConstantRange;
   renderer::vk_check_error(vkCreatePipelineLayout(renderer::Data::vk_device,
                                                   &pipelineLayoutCreateInfo, nullptr,
                                                   &renderer::EditorData::pipelineLayout_),
                            "Failed to create UI pipeline layout!");

   const VkVertexInputBindingDescription vertexBinding = {
      .binding = 0,
      .stride = sizeof(ImDrawVert),
      .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
   };
   const std::array< VkVertexInputAttributeDescription, 3 > vertexAttributes = {{
      {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = offsetof(ImDrawVert, pos)},
      {.location = 1, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = offsetof(ImDrawVert, uv)},
      {.location = 2, .binding = 0, .format = VK_FORMAT_R8G8B8A8_UNORM, .offset = offsetof(ImDrawVert, col)},
   }};

   renderer::EditorData::pipeline_ =
      renderer::GraphicsPipelineBuilder()
         .SetShaders("ui.vert.spv", "ui.frag.spv")
         .SetVertexInput(vertexBinding, vertexAttributes)
         .SetTopology(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
         .SetRasterizer(VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE)
         .SetMultisampling(renderer::Data::msaaSamples)
         .SetDepthTest(false, false, VK_COMPARE_OP_ALWAYS)
         .SetAlphaBlend(VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                        VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_FACTOR_ZERO)
         .SetColorFormat(renderData.swapChainImageFormat)
         .SetDepthFormat(renderData.depthImageFormat)
         .SetLayout(renderer::EditorData::pipelineLayout_)
         .Build(renderer::Data::vk_device, renderData.pipelineCache);
}

} // namespace looper
