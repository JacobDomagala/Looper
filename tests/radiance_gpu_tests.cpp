#include "renderer/command.hpp"
#include "renderer/helpers.hpp"
#include "renderer/pipeline_builder.hpp"
#include "renderer/renderer.hpp"
#include "renderer/shader.hpp"
#include "renderer/texture.hpp"

#include <glm/gtc/matrix_access.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

using namespace looper::renderer;

namespace {
uint32_t validationErrors = 0;

VKAPI_ATTR VkBool32 VKAPI_CALL
ValidationCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                   VkDebugUtilsMessageTypeFlagsEXT /*unused*/,
                   const VkDebugUtilsMessengerCallbackDataEXT* data, void* /*unused*/)
{
   if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0)
   {
      ++validationErrors;
      std::cerr << data->pMessage << '\n';
   }
   return VK_FALSE;
}

void
Require(bool condition, const char* message)
{
   if (!condition)
   {
      throw std::runtime_error(message);
   }
}

void
Upload(const Buffer& buffer, const void* source, size_t bytes)
{
   Require(buffer.mappedMemory_ != nullptr, "Test buffer is not mapped");
   memcpy(buffer.mappedMemory_, source, bytes);
}

Buffer
HostBuffer(size_t size, VkBufferUsageFlags usage)
{
   return Buffer::CreateBuffer(
      size, usage, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
}

glm::vec3
ToneMapFilmic(glm::vec3 color)
{
   color = glm::max(color, glm::vec3(0.0f));
   constexpr float startCompression = 0.8f;
   constexpr float desaturation = 0.15f;
   const float peak = std::max({color.r, color.g, color.b});
   if (peak <= startCompression)
   {
      return color;
   }
   constexpr float d = 1.0f - startCompression;
   const float newPeak = 1.0f - ((d * d) / (peak + d - startCompression));
   color *= newPeak / peak;
   const float g = 1.0f - (1.0f / ((desaturation * (peak - newPeak)) + 1.0f));
   return glm::mix(color, glm::vec3(newPeak), g);
}

void
CheckVisibleReceiver(const RenderData& data, const UniformBufferObject& uniform,
                     const std::vector< float >& irradiance, uint32_t frame)
{
   // Exercise the production sprite shaders as well as the compute output: an
   // incorrect UV crop or a widened main-camera projection must fail this test.
   const auto [width, height] = data.swapChainExtent;
   constexpr auto format = VK_FORMAT_R16G16B16A16_SFLOAT;
   const auto image =
      Texture::CreateImage(width, height, 1, VK_SAMPLE_COUNT_1_BIT, format, VK_IMAGE_TILING_OPTIMAL,
                           VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                           VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   auto* const view =
      Texture::CreateImageView(image.textureImage_, format, VK_IMAGE_ASPECT_COLOR_BIT, 1);

   VkPipelineLayoutCreateInfo layoutInfo = {};
   layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   layoutInfo.setLayoutCount = 1;
   layoutInfo.pSetLayouts = &data.descriptorSetLayout;
   VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
   vk_check_error(vkCreatePipelineLayout(Data::vk_device, &layoutInfo, nullptr, &pipelineLayout),
                  "Create receiver pipeline layout");

   const auto binding = Vertex::getBindingDescription();
   const auto attributes = Vertex::getAttributeDescriptions();
   auto* const pipeline =
      GraphicsPipelineBuilder()
         .SetShaders("vert.spv", "frag.spv")
         .SetVertexInput(binding, attributes)
         .SetTopology(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
         .SetRasterizer(VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE)
         .SetMultisampling(VK_SAMPLE_COUNT_1_BIT)
         .SetBlendDisabled()
         .SetColorFormat(format)
         .SetLayout(pipelineLayout)
         .Build(Data::vk_device);

   auto readback =
      HostBuffer(static_cast< size_t >(width) * height * 8, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   auto* const command = Command::BeginSingleTimeCommands();
   Command::TransitionImage(command, image.textureImage_, VK_IMAGE_LAYOUT_UNDEFINED,
                            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_NONE,
                            VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

   VkRenderingAttachmentInfo colorAttachment = {};
   colorAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
   colorAttachment.imageView = view;
   colorAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
   colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
   colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
   colorAttachment.clearValue = {};

   const VkRect2D scissor = {
      .offset = {.x = 0, .y = 0},
      .extent = {.width = width, .height = height},
   };
   const VkViewport viewport = {
      .x = 0.0f,
      .y = 0.0f,
      .width = static_cast< float >(width),
      .height = static_cast< float >(height),
      .minDepth = 0.0f,
      .maxDepth = 1.0f,
   };

   VkRenderingInfo renderingInfo = {};
   renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
   renderingInfo.renderArea = scissor;
   renderingInfo.layerCount = 1;
   renderingInfo.colorAttachmentCount = 1;
   renderingInfo.pColorAttachments = &colorAttachment;

   vkCmdBeginRendering(command, &renderingInfo);
   vkCmdSetViewport(command, 0, 1, &viewport);
   vkCmdSetScissor(command, 0, 1, &scissor);
   vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
   vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 0, 1,
                           &data.descriptorSets.at(frame), 0, nullptr);
   const VkDeviceSize offset = 0;
   vkCmdBindVertexBuffers(command, 0, 1, &data.vertexBuffer.at(2).buffer_, &offset);
   vkCmdBindIndexBuffer(command, data.indexBuffer.at(2).buffer_, 0, VK_INDEX_TYPE_UINT32);
   vkCmdDrawIndexed(command, 6, 1, 12, 0, 0); // Draw only the white receiver.
   vkCmdEndRendering(command);

   Command::TransitionImage(command, image.textureImage_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
                            VK_ACCESS_2_TRANSFER_READ_BIT);

   VkBufferImageCopy copy = {};
   copy.imageSubresource = {
      .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
      .mipLevel = 0,
      .baseArrayLayer = 0,
      .layerCount = 1,
   };
   copy.imageExtent = {.width = width, .height = height, .depth = 1};
   vkCmdCopyImageToBuffer(command, image.textureImage_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          readback.buffer_, 1, &copy);
   Command::EndSingleTimeCommands(command);
   Require(readback.mappedMemory_ != nullptr, "Read visible receiver");
   const auto* pixels = static_cast< const uint16_t* >(readback.mappedMemory_);
   const auto layout = GetCascadeLayout(width, height);
   for (const auto fraction : {
           glm::vec2{0.05f, 0.05f},
           glm::vec2{0.95f, 0.95f},
           glm::vec2{0.2f, 0.5f},
           glm::vec2{0.8f, 0.5f},
        })
   {
      const auto x = static_cast< uint32_t >(fraction.x * static_cast< float >(width));
      const auto y = static_cast< uint32_t >(fraction.y * static_cast< float >(height));
      const auto screenUV = (glm::vec2(x, y) + 0.5f) / glm::vec2(width, height);
      const auto lightPixel = ((screenUV - 0.5f) / uniform.lighting.w + 0.5f
                               + glm::vec2(uniform.viewport.z, uniform.viewport.w))
                                 * glm::vec2(layout.width, layout.height)
                              - 0.5f;
      const glm::ivec2 lower = glm::floor(lightPixel);
      const auto weight = glm::fract(lightPixel);
      const auto sample = [&](int dx, int dy, size_t component) {
         const auto px = static_cast< uint32_t >(
            std::clamp(lower.x + dx, 0, static_cast< int >(layout.width) - 1));
         const auto py = static_cast< uint32_t >(
            std::clamp(lower.y + dy, 0, static_cast< int >(layout.height) - 1));
         return irradiance.at((((static_cast< size_t >(py) * layout.width) + px) * 4) + component);
      };
      const auto index = ((static_cast< size_t >(y) * width) + x) * 4;
      const auto bilinear = [&](size_t component) {
         return glm::mix(glm::mix(sample(0, 0, component), sample(1, 0, component), weight.x),
                         glm::mix(sample(0, 1, component), sample(1, 1, component), weight.x),
                         weight.y);
      };
      const auto expectedMapped = ToneMapFilmic({bilinear(0), bilinear(1), bilinear(2)});
      const std::array< float, 3 > expectedChannels = {
         expectedMapped.r,
         expectedMapped.g,
         expectedMapped.b,
      };
      for (size_t component = 0; component < 3; ++component)
      {
         Require(std::abs(glm::unpackHalf1x16(pixels[index + component])
                          - expectedChannels.at(component))
                    < 0.01f,
                 "The sprite shader must sample the correct crop of expanded lighting");
      }
      Require(glm::unpackHalf1x16(pixels[index + 3]) == 1.0f,
              "Expanding lighting must not shrink visible sprites");
   }
   readback.Destroy();
   vkDestroyPipeline(Data::vk_device, pipeline, nullptr);
   vkDestroyPipelineLayout(Data::vk_device, pipelineLayout, nullptr);
   vkDestroyImageView(Data::vk_device, view, nullptr);
   vmaDestroyImage(Data::vk_hAllocator, image.textureImage_, image.allocation_);
}

void
RunScene(uint32_t width, uint32_t height)
{
   auto storage = std::make_unique< RenderData >();
   auto& data = *storage;
   data.swapChainExtent = {.width = width, .height = height};
   data.lighting.enabled = true;
   data.lighting.offscreenMargin = 0.0f;
   std::array< VkDescriptorSetLayoutBinding, 8 > bindings = {
      {
         {
            .binding = 0,
            .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            .pImmutableSamplers = nullptr,
         },
         {
            .binding = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
            .pImmutableSamplers = nullptr,
         },
         {
            .binding = 2,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = MAX_NUM_TEXTURES,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            .pImmutableSamplers = nullptr,
         },
         {
            .binding = 3,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            .pImmutableSamplers = nullptr,
         },
         {
            .binding = 4,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            .pImmutableSamplers = nullptr,
         },
         {
            .binding = 5,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            .pImmutableSamplers = nullptr,
         },
         {
            .binding = 6,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            .pImmutableSamplers = nullptr,
         },
         {
            .binding = 7,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            .pImmutableSamplers = nullptr,
         },
      },
   };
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
   vk_check_error(
      vkCreateDescriptorSetLayout(Data::vk_device, &layoutInfo, nullptr, &data.descriptorSetLayout),
      "Create test layout");
   data.radianceCascades.Create(data);
   data.fogOfWarPass.Create(data);

   auto const white = Texture::CreateImage(
      1, 1, 1, VK_SAMPLE_COUNT_1_BIT, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_TILING_OPTIMAL,
      VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   auto* const whiteView = Texture::CreateImageView(white.textureImage_, VK_FORMAT_R8G8B8A8_UNORM,
                                                    VK_IMAGE_ASPECT_COLOR_BIT, 1);
   VkSamplerCreateInfo samplerInfo = {};
   samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
   VkSampler sampler = VK_NULL_HANDLE;
   vk_check_error(vkCreateSampler(Data::vk_device, &samplerInfo, nullptr, &sampler),
                  "Create sampler");
   auto* command = Command::BeginSingleTimeCommands();
   Command::TransitionImage(command, white.textureImage_, VK_IMAGE_LAYOUT_UNDEFINED,
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE,
                            VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_CLEAR_BIT,
                            VK_ACCESS_2_TRANSFER_WRITE_BIT);
   const VkClearColorValue whiteColor = {{1.0f, 1.0f, 1.0f, 1.0f}};
   const VkImageSubresourceRange range = {
      .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
      .baseMipLevel = 0,
      .levelCount = 1,
      .baseArrayLayer = 0,
      .layerCount = 1,
   };
   vkCmdClearColorImage(command, white.textureImage_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                        &whiteColor, 1, &range);
   Command::TransitionImage(command, white.textureImage_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_CLEAR_BIT,
                            VK_ACCESS_2_TRANSFER_WRITE_BIT,
                            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
   Command::EndSingleTimeCommands(command);

   glm::mat4 projMat = glm::mat4(1.0f);
   glm::mat4 viewMat = glm::mat4(1.0f);
   UniformBufferObject uniform = {};
   uniform.viewProj = projMat * viewMat;
   uniform.lighting = {1.0f, 0.0f, 1.0f, GetLightingCoverageScale(data.lighting)};
   uniform.viewport = {static_cast< float >(width), static_cast< float >(height), 0.0f, 0.0f};
   auto uniformBuffer = HostBuffer(sizeof(uniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
   Upload(uniformBuffer, &uniform, sizeof(uniform));
   std::array< PerInstanceBuffer, 4 > instances = {};
   instances.at(0).model = glm::translate(glm::mat4(1.0f), {-0.6f, 0.0f, 0.0f})
                           * glm::scale(glm::mat4(1.0f), {0.2f, 0.8f, 1.0f});
   instances.at(0).color = glm::vec4(1.0f);
   instances.at(0).emissionOpacity = {8.0f, 2.0f, 0.0f, 1.0f};
   instances.at(1).model = glm::scale(glm::mat4(1.0f), {0.125f, 2.0f, 1.0f});
   instances.at(1).color = glm::vec4(1.0f);
   instances.at(1).emissionOpacity = {0.0f, 0.0f, 0.0f, 1.0f};
   instances.at(2).model = glm::scale(glm::mat4(1.0f), {2.0f, 2.0f, 1.0f});
   instances.at(2).color = glm::vec4(1.0f);
   instances.at(2).emissionOpacity = glm::vec4(0.0f); // Non-blocking white receiver.
   instances.at(3).model = glm::scale(glm::mat4(1.0f), {0.125f, 0.8f, 1.0f});
   instances.at(3).color = glm::vec4(1.0f);
   instances.at(3).emissionOpacity = {0.0f, 0.0f, 0.0f, -1.0f};
   auto instanceBuffer = HostBuffer(sizeof(instances), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   Upload(instanceBuffer, instances.data(), sizeof(instances));
   std::array< Vertex, 16 > vertices = {};
   constexpr std::array< glm::vec2, 4 > corners = {
      {{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f}},
   };
   for (uint32_t i = 0; i < vertices.size(); ++i)
   {
      vertices.at(i).position_ = {corners.at(i % 4), 0.0f};
      const auto spriteIndex = i / 4;
      vertices.at(i).texCoordsDraw_ = {0.5f, 0.5f, static_cast< float >(spriteIndex)};
   }
   constexpr std::array< uint32_t, 24 > indices = {
      0, 1, 2, 2, 3, 0, 4, 5, 6, 6, 7, 4, 8, 9, 10, 10, 11, 8, 12, 13, 14, 14, 15, 12,
   };
   data.vertexBuffer.at(2) = HostBuffer(sizeof(vertices), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
   data.indexBuffer.at(2) = HostBuffer(sizeof(indices), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
   Upload(data.vertexBuffer.at(2), vertices.data(), sizeof(vertices));
   Upload(data.indexBuffer.at(2), indices.data(), sizeof(indices));

   const std::array< VkDescriptorPoolSize, 3 > sizes = {
      {
         {.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .descriptorCount = 2},
         {.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 2},
         {
            .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 2 * (MAX_NUM_TEXTURES + 5),
         },
      },
   };
   VkDescriptorPoolCreateInfo poolInfo = {};
   poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
   poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
   poolInfo.maxSets = 2;
   poolInfo.poolSizeCount = static_cast< uint32_t >(sizes.size());
   poolInfo.pPoolSizes = sizes.data();
   vk_check_error(vkCreateDescriptorPool(Data::vk_device, &poolInfo, nullptr, &data.descriptorPool),
                  "Create test descriptor pool");
   std::array< VkDescriptorSetLayout, 2 > layouts = {
      data.descriptorSetLayout,
      data.descriptorSetLayout,
   };
   VkDescriptorSetAllocateInfo allocate = {};
   allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
   allocate.descriptorPool = data.descriptorPool;
   allocate.descriptorSetCount = 2;
   allocate.pSetLayouts = layouts.data();
   data.descriptorSets.resize(2);
   vk_check_error(vkAllocateDescriptorSets(Data::vk_device, &allocate, data.descriptorSets.data()),
                  "Allocate test descriptors");
   const VkDescriptorImageInfo whiteTexture = {
      .sampler = sampler,
      .imageView = whiteView,
      .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
   };
   const VkDescriptorBufferInfo uniformInfo = {
      .buffer = uniformBuffer.buffer_,
      .offset = 0,
      .range = sizeof(uniform),
   };
   const VkDescriptorBufferInfo instanceInfo = {
      .buffer = instanceBuffer.buffer_,
      .offset = 0,
      .range = sizeof(instances),
   };
   for (uint32_t frame = 0; frame < 2; ++frame)
   {
      const auto irradiance = data.radianceCascades.GetIrradiance(frame);
      const auto irradianceDirX = data.radianceCascades.GetIrradianceDirX(frame);
      const auto irradianceDirY = data.radianceCascades.GetIrradianceDirY(frame);
      const auto fogVisibility = data.fogOfWarPass.GetVisibility(frame);
      const auto fogExplored = data.fogOfWarPass.GetExplored();
      std::array< VkWriteDescriptorSet, 8 > writes = {};
      for (uint32_t binding = 0; binding < writes.size(); ++binding)
      {
         writes.at(binding).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
         writes.at(binding).dstSet = data.descriptorSets.at(frame);
         writes.at(binding).dstBinding = binding;
         writes.at(binding).descriptorType = bindings.at(binding).descriptorType;
         writes.at(binding).descriptorCount = 1;
      }
      writes.at(0).pBufferInfo = &uniformInfo;
      writes.at(1).pBufferInfo = &instanceInfo;
      writes.at(2).pImageInfo = &whiteTexture;
      writes.at(3).pImageInfo = &irradiance;
      writes.at(4).pImageInfo = &irradianceDirX;
      writes.at(5).pImageInfo = &irradianceDirY;
      writes.at(6).pImageInfo = &fogVisibility;
      writes.at(7).pImageInfo = &fogExplored;
      vkUpdateDescriptorSets(Data::vk_device, static_cast< uint32_t >(writes.size()), writes.data(),
                             0, nullptr);
   }

   const auto layout = GetCascadeLayout(width, height);
   const auto readbackSize =
      static_cast< size_t >(layout.width) * layout.height * 4 * sizeof(uint16_t);
   auto readback = HostBuffer(readbackSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   const auto readImage = [&](VkImage image, bool requireNonnegative) {
      auto* const cmd = Command::BeginSingleTimeCommands();
      Command::TransitionImage(cmd, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_NONE,
                               VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
      VkBufferImageCopy copy = {};
      copy.imageSubresource = {
         .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
         .mipLevel = 0,
         .baseArrayLayer = 0,
         .layerCount = 1,
      };
      copy.imageExtent = {.width = layout.width, .height = layout.height, .depth = 1};
      vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer_, 1,
                             &copy);
      Command::TransitionImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                               VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_NONE,
                               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
      Command::EndSingleTimeCommands(cmd);
      Require(readback.mappedMemory_ != nullptr, "Read irradiance");
      const auto* halves = static_cast< const uint16_t* >(readback.mappedMemory_);
      std::vector< float > pixels(readbackSize / sizeof(uint16_t));
      std::transform(halves, halves + pixels.size(), pixels.begin(),
                     [](uint16_t value) { return glm::unpackHalf1x16(value); });
      for (const auto value : pixels)
      {
         Require(std::isfinite(value) && (!requireNonnegative || value >= 0.0f),
                 "Irradiance must be finite and nonnegative");
      }
      return pixels;
   };
   const auto render = [&](uint32_t frame) {
      data.projMat = projMat;
      data.viewMat = viewMat;
      uniform.viewProj = projMat * viewMat;
      const auto capture = GetLightingCapture(uniform.viewProj, layout, data.lighting);
      uniform.viewport.z = capture.uvOffset.x;
      uniform.viewport.w = capture.uvOffset.y;
      Upload(uniformBuffer, &uniform, sizeof(uniform));
      auto* const cmd = Command::BeginSingleTimeCommands();
      data.radianceCascades.Record(cmd, data, frame);
      Command::EndSingleTimeCommands(cmd);
      return readImage(data.radianceCascades.GetIrradianceImage(frame), true);
   };

   data.numMeshes.at(2) = 1;
   const auto lit = render(0);
   const auto sample =
      ((static_cast< size_t >(layout.height / 2) * layout.width) + (layout.width * 4 / 5)) * 4;
   Require(lit.at(sample) > 0.01f && lit.at(sample + 1) > 0.0f && lit.at(sample + 2) == 0.0f,
           "An emissive sprite must propagate its color into empty space");
   data.numMeshes.at(2) = 2;
   const auto shadow = render(1);
   std::cout << width << 'x' << height << ": lit=" << lit.at(sample)
             << ", behind wall=" << shadow.at(sample) << '\n';
   Require(shadow.at(sample) < lit.at(sample) * 0.15f,
           "An opaque wall must block propagated light");
   instances.at(1).emissionOpacity.w = -1.0f; // Unlit, zero blocking opacity.
   Upload(instanceBuffer, instances.data(), sizeof(instances));
   const auto nonblocking = render(1);
   Require(std::abs(nonblocking.at(sample) - lit.at(sample)) < 0.001f,
           "An unlit, non-blocking sprite must not enter the lighting field");
   instances.at(1).emissionOpacity.w = -2.0f; // Unlit, fully blocking opacity.
   Upload(instanceBuffer, instances.data(), sizeof(instances));
   const auto unlitWall = render(1);
   Require(unlitWall.at(sample) < lit.at(sample) * 0.15f,
           "Blocking must work independently of receiving light");
   // Reuse a frame after hiding the emitter: no stale radiance or transparent-sprite occlusion.
   instances.at(0).color.a = 0.0f;
   Upload(instanceBuffer, instances.data(), sizeof(instances));
   const auto dark = render(0);
   for (size_t i = 0; i < dark.size(); i += 4)
   {
      Require(dark.at(i) == 0.0f && dark.at(i + 1) == 0.0f && dark.at(i + 2) == 0.0f,
              "Hidden emitters must leave no residual light in a reused frame");
   }
   data.numMeshes.at(2) = 0;
   const auto empty = render(1);
   Require(empty.at(sample) == 0.0f, "An empty scene must resolve to black");
   data.lighting.enabled = false;
   command = Command::BeginSingleTimeCommands();
   data.radianceCascades.Record(command, data, 0);
   Command::EndSingleTimeCommands(command);
   data.lighting.enabled = true;
   instances.at(0).color.a = 1.0f;
   Upload(instanceBuffer, instances.data(), sizeof(instances));
   data.numMeshes.at(2) = 1;
   const auto reenabled = render(0);
   Require(std::abs(reenabled.at(sample) - lit.at(sample)) < 0.001f,
           "Re-enabling lighting must regenerate the current scene");
   instances.at(0).model =
      glm::column(instances.at(0).model, 3, glm::vec4{-2.0f, 0.0f, 0.0f, 1.0f});
   Upload(instanceBuffer, instances.data(), sizeof(instances));
   const auto offscreen = render(0);
   for (size_t i = 0; i < offscreen.size(); i += 4)
   {
      Require(offscreen.at(i) == 0.0f && offscreen.at(i + 1) == 0.0f && offscreen.at(i + 2) == 0.0f,
              "Zero margin must retain viewport-only capture without clamped edge light");
   }

   data.lighting.offscreenMargin = 0.5f;
   uniform.lighting.w = GetLightingCoverageScale(data.lighting);
   Upload(uniformBuffer, &uniform, sizeof(uniform));
   const auto center =
      ((static_cast< size_t >(layout.height / 2) * layout.width) + (layout.width / 2)) * 4;
   for (const auto direction :
        {glm::vec2{-1, 0}, glm::vec2{1, 0}, glm::vec2{0, -1}, glm::vec2{0, 1}})
   {
      const auto rotation =
         glm::rotate(glm::mat4(1.0f), std::atan2(direction.y, direction.x), {0.0f, 0.0f, 1.0f});
      instances.at(0).model = glm::translate(glm::mat4(1.0f), glm::vec3(direction * 1.35f, 0.0f))
                              * rotation * glm::scale(glm::mat4(1.0f), {0.25f, 0.8f, 1.0f});
      instances.at(1).model = glm::translate(glm::mat4(1.0f), glm::vec3(direction * 1.1f, 0.0f))
                              * rotation * glm::scale(glm::mat4(1.0f), {0.15f, 4.0f, 1.0f});
      instances.at(1).emissionOpacity.w = 1.0f;
      Upload(instanceBuffer, instances.data(), sizeof(instances));
      data.numMeshes.at(2) = 1;
      const auto expanded = render(0);
      Require(expanded.at(center) > 0.01f && expanded.at(center + 1) > 0.0f,
              "A fully off-screen emitter must illuminate the visible viewport on every edge");
      CheckVisibleReceiver(data, uniform, expanded, 0);
      data.numMeshes.at(2) = 2;
      const auto blocked = render(1);
      Require(blocked.at(center) < expanded.at(center) * 0.15f,
              "Off-screen walls must block off-screen emitters");
   }

   // Coverage changes must take effect without recreating resources or retaining old light.
   data.numMeshes.at(2) = 1;
   instances.at(0).model = glm::translate(glm::mat4(1.0f), {-3.0f, 0.0f, 0.0f})
                           * glm::scale(glm::mat4(1.0f), {0.3f, 1.0f, 1.0f});
   Upload(instanceBuffer, instances.data(), sizeof(instances));
   const auto beyondMargin = render(0);
   Require(beyondMargin.at(center) == 0.0f,
           "Emitters beyond the capture margin must leave no stale light");
   data.lighting.offscreenMargin = 2.0f;
   uniform.lighting.w = GetLightingCoverageScale(data.lighting);
   Upload(uniformBuffer, &uniform, sizeof(uniform));
   const auto extended = render(0);
   Require(extended.at(center) > 0.01f, "Increasing the margin must include more distant emitters");
   CheckVisibleReceiver(data, uniform, extended, 0);
   data.lighting.offscreenMargin = 0.0f;
   uniform.lighting.w = GetLightingCoverageScale(data.lighting);
   Upload(uniformBuffer, &uniform, sizeof(uniform));
   const auto reduced = render(0);
   Require(reduced.at(center) == 0.0f,
           "Reducing the margin must remove out-of-range light immediately");

   // A fixed world-space emitter crosses a moving/zooming camera's edge.
   data.lighting.offscreenMargin = 0.5f;
   uniform.lighting.w = GetLightingCoverageScale(data.lighting);
   instances.at(0).model = glm::translate(glm::mat4(1.0f), {-0.6f, 0.0f, 0.0f})
                           * glm::scale(glm::mat4(1.0f), {0.2f, 0.8f, 1.0f});
   for (const float cameraX : {0.0f, 0.75f, 1.0f})
   {
      viewMat = glm::translate(glm::mat4(1.0f), {-cameraX, 0.1f, 0.0f});
      projMat = glm::scale(glm::mat4(1.0f), {1.1f, -1.1f, 1.0f});
      uniform.viewProj = projMat * viewMat;
      instances.at(2).model =
         glm::inverse(uniform.viewProj) * glm::scale(glm::mat4(1.0f), {2.0f, 2.0f, 1.0f});
      Upload(uniformBuffer, &uniform, sizeof(uniform));
      Upload(instanceBuffer, instances.data(), sizeof(instances));
      const auto moved = render(1);
      Require(moved.at(center) > 0.01f,
              "Camera movement must retain light after the emitter leaves view");
      CheckVisibleReceiver(data, uniform, moved, 1);
   }
   std::cout << "Off-screen emitters, blockers, coverage changes, camera movement, and visible "
                "shading passed\n";

   // Compare the same world-space point while only the camera moves by fractions
   // of a lighting texel. A camera-locked capture/probe grid makes this pulse.
   if (width < 200)
   {
      projMat = glm::mat4(1.0f);
      instances.at(0).model = glm::translate(glm::mat4(1.0f), {-0.6f, 0.0f, 0.0f})
                              * glm::scale(glm::mat4(1.0f), {0.08f, 0.3f, 1.0f});
      Upload(instanceBuffer, instances.data(), sizeof(instances));
      float minimum = std::numeric_limits< float >::max();
      float maximum = 0.0f;
      for (uint32_t step = 0; step < 48; ++step)
      {
         const float cameraX = (static_cast< float >(step) - 24.0f) * uniform.lighting.w
                               / static_cast< float >(layout.width) * 0.5f;
         viewMat = glm::translate(glm::mat4(1.0f), {-cameraX, -cameraX * 0.2f, 0.0f});
         uniform.viewProj = projMat * viewMat;
         Upload(uniformBuffer, &uniform, sizeof(uniform));
         const auto pixels = render(step % 2);
         const auto clip = uniform.viewProj * glm::vec4(0.4f, 0.15f, 0.0f, 1.0f);
         const auto uv = glm::vec2(clip) / clip.w / uniform.lighting.w * 0.5f + 0.5f
                         + glm::vec2(uniform.viewport.z, uniform.viewport.w);
         const auto texel = uv * glm::vec2(layout.width, layout.height) - 0.5f;
         const glm::ivec2 lower = glm::floor(texel);
         const auto weight = glm::fract(texel);
         const auto sampleRed = [&](int dx, int dy) {
            const auto x = static_cast< uint32_t >(lower.x + dx);
            const auto y = static_cast< uint32_t >(lower.y + dy);
            return pixels.at(((static_cast< size_t >(y) * layout.width) + x) * 4);
         };
         const float light =
            glm::mix(glm::mix(sampleRed(0, 0), sampleRed(1, 0), weight.x),
                     glm::mix(sampleRed(0, 1), sampleRed(1, 1), weight.x), weight.y);
         minimum = std::min(minimum, light);
         maximum = std::max(maximum, light);
      }
      std::cout << "Camera pan brightness range: " << minimum << " - " << maximum << '\n';
      Require(maximum > 0.01f && maximum - minimum < maximum * 0.02f,
              "Camera panning must not make a stationary light pulse at a fixed world position");

      // Non-blocking emitter (opacity == 0) must emit without casting shadows on other lights.
      data.lighting.offscreenMargin = 0.0f;
      data.lighting.bounce = 0.0f;
      uniform.lighting.w = GetLightingCoverageScale(data.lighting);
      projMat = glm::mat4(1.0f);
      viewMat = glm::mat4(1.0f);
      uniform.viewProj = glm::mat4(1.0f);
      instances.at(0).model = glm::translate(glm::mat4(1.0f), {-0.6f, 0.0f, 0.0f})
                              * glm::scale(glm::mat4(1.0f), {0.2f, 0.8f, 1.0f});
      instances.at(0).color = glm::vec4(1.0f);
      instances.at(0).emissionOpacity = {8.0f, 0.0f, 0.0f, 1.0f};
      instances.at(1).model = glm::scale(glm::mat4(1.0f), {0.15f, 2.0f, 1.0f});
      instances.at(1).color = glm::vec4(1.0f);
      instances.at(1).emissionOpacity = {0.0f, 0.0f, 6.0f, 0.0f}; // Non-blocking blue emitter.
      Upload(uniformBuffer, &uniform, sizeof(uniform));
      Upload(instanceBuffer, instances.data(), sizeof(instances));
      data.numMeshes.at(2) = 1;
      const auto redOnly = render(0);
      data.numMeshes.at(2) = 2;
      const auto throughNonBlocking = render(1);
      Require(throughNonBlocking.at(sample) > redOnly.at(sample) * 0.85f
                 && throughNonBlocking.at(sample + 2) > 0.05f,
              "A non-blocking emitter must emit light without blocking light behind it");

      // Directional L1 irradiance must point toward the light source (-X when light is on left,
      // +X when light is on right).
      data.numMeshes.at(2) = 1;
      render(0);
      const auto dirLeft = readImage(data.radianceCascades.GetIrradianceDirXImage(0), false);
      instances.at(0).model = glm::translate(glm::mat4(1.0f), {0.6f, 0.0f, 0.0f})
                              * glm::scale(glm::mat4(1.0f), {0.2f, 0.8f, 1.0f});
      Upload(instanceBuffer, instances.data(), sizeof(instances));
      render(1);
      const auto dirRight = readImage(data.radianceCascades.GetIrradianceDirXImage(1), false);
      Require(dirLeft.at(center) < -0.01f && dirRight.at(center) > 0.01f,
              "Directional L1 irradiance must point toward the dominant light source");

      // Bilinear Fix thin-wall anti-leaking: a thin (~2-texel) opaque wall must block bright light.
      instances.at(0).model = glm::translate(glm::mat4(1.0f), {-0.35f, 0.0f, 0.0f})
                              * glm::scale(glm::mat4(1.0f), {0.2f, 0.8f, 1.0f});
      instances.at(0).emissionOpacity = {20.0f, 5.0f, 0.0f, 1.0f};
      const float thinWallNDC = 4.5f / static_cast< float >(layout.width);
      instances.at(1).model = glm::scale(glm::mat4(1.0f), {thinWallNDC, 2.0f, 1.0f});
      instances.at(1).emissionOpacity = {0.0f, 0.0f, 0.0f, 1.0f};
      Upload(instanceBuffer, instances.data(), sizeof(instances));
      data.numMeshes.at(2) = 1;
      const auto thinUnblocked = render(0);
      data.numMeshes.at(2) = 2;
      const auto thinBlocked = render(1);
      const auto behindThinWall =
         ((static_cast< size_t >(layout.height / 2) * layout.width) + (layout.width * 3 / 5)) * 4;
      Require(thinBlocked.at(behindThinWall) < thinUnblocked.at(behindThinWall) * 0.05f,
              "Bilinear Fix must prevent light leaking through a thin opaque wall");

      // Sub-texel light strip dilation at high off-screen margin (margin == 2.0).
      data.lighting.offscreenMargin = 2.0f;
      uniform.lighting.w = GetLightingCoverageScale(data.lighting);
      const float subTexelNDC = 0.7f * uniform.lighting.w / static_cast< float >(layout.width);
      instances.at(0).model = glm::translate(glm::mat4(1.0f), {-0.5f, 0.0f, 0.0f})
                              * glm::scale(glm::mat4(1.0f), {subTexelNDC, 0.8f, 1.0f});
      instances.at(0).emissionOpacity = {20.0f, 4.0f, 0.0f, 1.0f};
      Upload(uniformBuffer, &uniform, sizeof(uniform));
      Upload(instanceBuffer, instances.data(), sizeof(instances));
      data.numMeshes.at(2) = 1;
      const auto subTexelLit = render(0);
      Require(subTexelLit.at(center) > 0.005f,
              "Sub-texel emitters must remain visible with energy-conserving dilation");

      // Single-frame diffuse bounce GI: a lit white wall bounces light into a shadowed nook.
      data.lighting.offscreenMargin = 0.0f;
      uniform.lighting.w = GetLightingCoverageScale(data.lighting);
      Upload(uniformBuffer, &uniform, sizeof(uniform));
      // Emitter at bottom-left, divider wall in center-bottom blocking direct path to bottom-right,
      // and a white reflector wall across the top visible from both sides.
      instances.at(0).model = glm::translate(glm::mat4(1.0f), {-0.6f, 0.5f, 0.0f})
                              * glm::scale(glm::mat4(1.0f), {0.25f, 0.3f, 1.0f});
      instances.at(0).color = glm::vec4(1.0f);
      instances.at(0).emissionOpacity = {18.0f, 6.0f, 0.0f, 1.0f};
      instances.at(1).model = glm::translate(glm::mat4(1.0f), {0.0f, 0.35f, 0.0f})
                              * glm::scale(glm::mat4(1.0f), {0.15f, 1.3f, 1.0f});
      instances.at(1).color = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
      instances.at(1).emissionOpacity = {0.0f, 0.0f, 0.0f, 1.0f}; // Dark opaque divider.
      instances.at(2).model = glm::translate(glm::mat4(1.0f), {0.0f, -0.75f, 0.0f})
                              * glm::scale(glm::mat4(1.0f), {1.6f, 0.2f, 1.0f});
      instances.at(2).color = glm::vec4(1.0f);
      instances.at(2).emissionOpacity = {0.0f, 0.0f, 0.0f, 1.0f}; // Lit white top reflector.
      Upload(instanceBuffer, instances.data(), sizeof(instances));
      data.numMeshes.at(2) = 3;
      const auto shadowNook =
         ((static_cast< size_t >(layout.height * 4 / 5) * layout.width) + (layout.width * 4 / 5))
         * 4;
      data.lighting.bounce = 0.0f;
      const auto noBounce = render(0);
      data.lighting.bounce = 0.7f;
      (void)render(1); // Prime history from frame 0's direct lighting.
      const auto withBounce = render(0);
      Require(withBounce.at(shadowNook) > noBounce.at(shadowNook) + 0.01f,
              "Diffuse bounce GI must reflect light from lit surfaces into shadowed areas");
      data.lighting.bounce = 0.0f;
      const auto bounceDisabled = render(1);
      Require(std::abs(bounceDisabled.at(shadowNook) - noBounce.at(shadowNook)) < 0.002f,
              "Disabling bounce GI must immediately remove bounced light");
      std::cout << "Non-blocking emitters, L1 directionality, thin-wall anti-leaking, sub-texel "
                   "dilation, and bounce GI passed\n";
   }

   readback.Destroy();
   vkDestroyDescriptorPool(Data::vk_device, data.descriptorPool, nullptr);
   data.radianceCascades.Destroy();
   data.fogOfWarPass.Destroy();
   vkDestroyDescriptorSetLayout(Data::vk_device, data.descriptorSetLayout, nullptr);
   data.vertexBuffer.at(2).Destroy();
   data.indexBuffer.at(2).Destroy();
   uniformBuffer.Destroy();
   instanceBuffer.Destroy();
   vkDestroySampler(Data::vk_device, sampler, nullptr);
   vkDestroyImageView(Data::vk_device, whiteView, nullptr);
   vmaDestroyImage(Data::vk_hAllocator, white.textureImage_, white.allocation_);
}

void
RunHeightOcclusionTest()
{
   constexpr uint32_t width = 256;
   constexpr uint32_t height = 128;
   auto storage = std::make_unique< RenderData >();
   auto& data = *storage;
   data.swapChainExtent = {.width = width, .height = height};
   data.lighting.enabled = true;
   data.lighting.offscreenMargin = 0.0f;

   std::array< VkDescriptorSetLayoutBinding, 8 > bindings = {
      {
         {
            .binding = 0,
            .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            .pImmutableSamplers = nullptr,
         },
         {
            .binding = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
            .pImmutableSamplers = nullptr,
         },
         {
            .binding = 2,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = MAX_NUM_TEXTURES,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            .pImmutableSamplers = nullptr,
         },
         {
            .binding = 3,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            .pImmutableSamplers = nullptr,
         },
         {
            .binding = 4,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            .pImmutableSamplers = nullptr,
         },
         {
            .binding = 5,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            .pImmutableSamplers = nullptr,
         },
         {
            .binding = 6,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            .pImmutableSamplers = nullptr,
         },
         {
            .binding = 7,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            .pImmutableSamplers = nullptr,
         },
      },
   };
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
   vk_check_error(
      vkCreateDescriptorSetLayout(Data::vk_device, &layoutInfo, nullptr, &data.descriptorSetLayout),
      "Create height test layout");
   data.radianceCascades.Create(data);
   data.fogOfWarPass.Create(data);

   // Slot 0: white diffuse, Slot 1: low curb (0.41), Slot 2: medium prop (0.52), Slot 3: tall wall (0.85).
   struct TestTex
   {
      VulkanImage image;
      VkImageView view = VK_NULL_HANDLE;
   };
   const std::array< std::pair< VkFormat, VkClearColorValue >, 4 > texSpecs = {
      {
         {VK_FORMAT_R8G8B8A8_UNORM, {{1.0f, 1.0f, 1.0f, 1.0f}}},
         {VK_FORMAT_R8_UNORM, {{0.41f, 0.0f, 0.0f, 1.0f}}},
         {VK_FORMAT_R8_UNORM, {{0.52f, 0.0f, 0.0f, 1.0f}}},
         {VK_FORMAT_R8_UNORM, {{0.85f, 0.0f, 0.0f, 1.0f}}},
      },
   };
   std::array< TestTex, 4 > textures = {};
   const VkImageSubresourceRange range = {
      .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
      .baseMipLevel = 0,
      .levelCount = 1,
      .baseArrayLayer = 0,
      .layerCount = 1,
   };
   auto* initCmd = Command::BeginSingleTimeCommands();
   for (size_t i = 0; i < texSpecs.size(); ++i)
   {
      textures.at(i).image = Texture::CreateImage(
         1, 1, 1, VK_SAMPLE_COUNT_1_BIT, texSpecs.at(i).first, VK_IMAGE_TILING_OPTIMAL,
         VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
         VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
      textures.at(i).view = Texture::CreateImageView(textures.at(i).image.textureImage_,
                                                     texSpecs.at(i).first,
                                                     VK_IMAGE_ASPECT_COLOR_BIT, 1);
      Command::TransitionImage(initCmd, textures.at(i).image.textureImage_,
                               VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
                               VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
      vkCmdClearColorImage(initCmd, textures.at(i).image.textureImage_,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &texSpecs.at(i).second, 1, &range);
      Command::TransitionImage(initCmd, textures.at(i).image.textureImage_,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                               VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
   }
   Command::EndSingleTimeCommands(initCmd);

   VkSamplerCreateInfo samplerInfo = {};
   samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
   VkSampler sampler = VK_NULL_HANDLE;
   vk_check_error(vkCreateSampler(Data::vk_device, &samplerInfo, nullptr, &sampler),
                  "Create height test sampler");

   UniformBufferObject uniform = {};
   uniform.viewProj = glm::mat4(1.0f);
   uniform.lighting = {1.0f, 0.0f, 1.0f, GetLightingCoverageScale(data.lighting)};
   uniform.viewport = {static_cast< float >(width), static_cast< float >(height), 0.0f, 0.0f};
   auto uniformBuffer = HostBuffer(sizeof(uniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
   Upload(uniformBuffer, &uniform, sizeof(uniform));

   std::array< PerInstanceBuffer, 2 > instances = {};
   instances.at(0).model = glm::translate(glm::mat4(1.0f), {-0.75f, 0.0f, 0.0f})
                           * glm::scale(glm::mat4(1.0f), {0.15f, 1.6f, 1.0f});
   instances.at(0).color = glm::vec4(1.0f);
   instances.at(0).emissionOpacity = {12.0f, 4.0f, 0.0f, 1.0f};
   instances.at(1).model = glm::translate(glm::mat4(1.0f), {-0.25f, 0.0f, 0.0f})
                           * glm::scale(glm::mat4(1.0f), {0.06f, 2.0f, 1.0f});
   instances.at(1).color = glm::vec4(1.0f);
   instances.at(1).emissionOpacity = {0.0f, 0.0f, 0.0f, 0.85f};
   auto instanceBuffer = HostBuffer(sizeof(instances), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   Upload(instanceBuffer, instances.data(), sizeof(instances));

   std::array< Vertex, 8 > vertices = {};
   constexpr std::array< glm::vec2, 4 > corners = {
      {{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f}},
   };
   for (uint32_t i = 0; i < vertices.size(); ++i)
   {
      vertices.at(i).position_ = {corners.at(i % 4), 0.0f};
      const auto spriteIndex = i / 4;
      vertices.at(i).texCoordsDraw_ = {0.5f, 0.5f, static_cast< float >(spriteIndex)};
   }
   constexpr std::array< uint32_t, 12 > indices = {0, 1, 2, 2, 3, 0, 4, 5, 6, 6, 7, 4};
   data.vertexBuffer.at(2) = HostBuffer(sizeof(vertices), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
   data.indexBuffer.at(2) = HostBuffer(sizeof(indices), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
   Upload(data.vertexBuffer.at(2), vertices.data(), sizeof(vertices));
   Upload(data.indexBuffer.at(2), indices.data(), sizeof(indices));

   const std::array< VkDescriptorPoolSize, 3 > sizes = {
      {
         {.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .descriptorCount = 2},
         {.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 2},
         {
            .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 2 * (MAX_NUM_TEXTURES + 5),
         },
      },
   };
   VkDescriptorPoolCreateInfo poolInfo = {};
   poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
   poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
   poolInfo.maxSets = 2;
   poolInfo.poolSizeCount = static_cast< uint32_t >(sizes.size());
   poolInfo.pPoolSizes = sizes.data();
   vk_check_error(vkCreateDescriptorPool(Data::vk_device, &poolInfo, nullptr, &data.descriptorPool),
                  "Create height test descriptor pool");

   const std::array< VkDescriptorSetLayout, 2 > layouts = {
      data.descriptorSetLayout,
      data.descriptorSetLayout,
   };
   VkDescriptorSetAllocateInfo allocate = {};
   allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
   allocate.descriptorPool = data.descriptorPool;
   allocate.descriptorSetCount = 2;
   allocate.pSetLayouts = layouts.data();
   data.descriptorSets.resize(2);
   vk_check_error(vkAllocateDescriptorSets(Data::vk_device, &allocate, data.descriptorSets.data()),
                  "Allocate height test descriptors");

   std::array< VkDescriptorImageInfo, 4 > texInfos = {};
   for (size_t i = 0; i < texInfos.size(); ++i)
   {
      texInfos.at(i) = {
         .sampler = sampler,
         .imageView = textures.at(i).view,
         .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
      };
   }
   const VkDescriptorBufferInfo uniformInfo = {
      .buffer = uniformBuffer.buffer_,
      .offset = 0,
      .range = sizeof(uniform),
   };
   const VkDescriptorBufferInfo instanceInfo = {
      .buffer = instanceBuffer.buffer_,
      .offset = 0,
      .range = sizeof(instances),
   };
   for (uint32_t frame = 0; frame < 2; ++frame)
   {
      const auto irradiance = data.radianceCascades.GetIrradiance(frame);
      const auto irradianceDirX = data.radianceCascades.GetIrradianceDirX(frame);
      const auto irradianceDirY = data.radianceCascades.GetIrradianceDirY(frame);
      const auto fogVisibility = data.fogOfWarPass.GetVisibility(frame);
      const auto fogExplored = data.fogOfWarPass.GetExplored();
      std::array< VkWriteDescriptorSet, 8 > writes = {};
      for (uint32_t b = 0; b < writes.size(); ++b)
      {
         writes.at(b).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
         writes.at(b).dstSet = data.descriptorSets.at(frame);
         writes.at(b).dstBinding = b;
         writes.at(b).descriptorType = bindings.at(b).descriptorType;
         writes.at(b).descriptorCount = b == 2 ? static_cast< uint32_t >(texInfos.size()) : 1U;
      }
      writes.at(0).pBufferInfo = &uniformInfo;
      writes.at(1).pBufferInfo = &instanceInfo;
      writes.at(2).pImageInfo = texInfos.data();
      writes.at(3).pImageInfo = &irradiance;
      writes.at(4).pImageInfo = &irradianceDirX;
      writes.at(5).pImageInfo = &irradianceDirY;
      writes.at(6).pImageInfo = &fogVisibility;
      writes.at(7).pImageInfo = &fogExplored;
      vkUpdateDescriptorSets(Data::vk_device, static_cast< uint32_t >(writes.size()),
                             writes.data(), 0, nullptr);
   }

   const auto layout = GetCascadeLayout(width, height);
   auto readback = HostBuffer(static_cast< size_t >(layout.width) * layout.height * 8,
                              VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   const auto render = [&](uint32_t frame) {
      auto* cmd = Command::BeginSingleTimeCommands();
      data.radianceCascades.Record(cmd, data, frame);
      auto* const image = data.radianceCascades.GetIrradianceImage(frame);
      Command::TransitionImage(cmd, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_NONE,
                               VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
      VkBufferImageCopy copy = {};
      copy.imageSubresource = {
         .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
         .mipLevel = 0,
         .baseArrayLayer = 0,
         .layerCount = 1,
      };
      copy.imageExtent = {.width = layout.width, .height = layout.height, .depth = 1};
      vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer_, 1,
                             &copy);
      Command::TransitionImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                               VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_NONE,
                               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
      Command::EndSingleTimeCommands(cmd);
      const auto* raw = static_cast< const uint16_t* >(readback.mappedMemory_);
      std::vector< float > pixels(static_cast< size_t >(layout.width) * layout.height * 4);
      std::transform(raw, raw + pixels.size(), pixels.begin(), glm::unpackHalf1x16);
      return pixels;
   };

   const size_t row = layout.height / 2;
   // Blocker center is at x = -0.25 NDC (37.5% of width, width ~5 texels).
   // Near sample is ~6 texels behind blocker edge; far sample is ~78 texels behind blocker.
   const size_t nearIdx = ((row * layout.width) + static_cast< size_t >(layout.width * 43 / 100)) * 4;
   const size_t farIdx = ((row * layout.width) + static_cast< size_t >(layout.width * 85 / 100)) * 4;

   data.numMeshes.at(2) = 1;
   const auto unblocked = render(0);
   const float unblockedNear = unblocked.at(nearIdx);
   const float unblockedFar = unblocked.at(farIdx);
   Require(unblockedNear > 0.1f && unblockedFar > 0.05f,
           "Height occlusion test baseline must illuminate both near and far probes");

   // 1. Low curb (height = 0.41 <= 0.45): must NOT block light anywhere.
   data.numMeshes.at(2) = 2;
   instances.at(1).texSamples.z = PackOptionalTextureIDs(-1, 1);
   instances.at(1).emissionOpacity = {0.0f, 0.0f, 0.0f, 0.85f};
   Upload(instanceBuffer, instances.data(), sizeof(instances));
   const auto curb = render(1);
   Require(curb.at(nearIdx) > unblockedNear * 0.90f && curb.at(farIdx) > unblockedFar * 0.90f,
           "Low curb height map must let light pass without casting a shadow");

   // 2. Medium prop (height = 0.52, opacity = 0.85): casts local contact shadow near, lets light
   // pass to distant regions.
   instances.at(1).texSamples.z = PackOptionalTextureIDs(-1, 2);
   instances.at(1).emissionOpacity = {0.0f, 0.0f, 0.0f, 0.85f};
   Upload(instanceBuffer, instances.data(), sizeof(instances));
   const auto medium = render(0);
   Require(medium.at(nearIdx) < unblockedNear * 0.50f,
           "Medium-height prop must cast a local contact shadow immediately behind it");
   Require(medium.at(farIdx) > unblockedFar * 0.80f,
           "Medium-height prop must not block distant light behind it");

   // 3. Tall wall (height = 0.85 >= 0.68): blocks light at both near and far distances.
   instances.at(1).texSamples.z = PackOptionalTextureIDs(-1, 3);
   instances.at(1).emissionOpacity = {0.0f, 0.0f, 0.0f, 0.85f};
   Upload(instanceBuffer, instances.data(), sizeof(instances));
   const auto wall = render(1);
   Require(wall.at(nearIdx) < unblockedNear * 0.15f && wall.at(farIdx) < unblockedFar * 0.15f,
           "Tall wall height map must block light at both near and far distances");

   // 4. Full-opacity solid building (opacity = 1.0, height = 0.57): blocks at all distances.
   instances.at(1).texSamples.z = PackOptionalTextureIDs(-1, 2);
   instances.at(1).emissionOpacity = {0.0f, 0.0f, 0.0f, 1.0f};
   Upload(instanceBuffer, instances.data(), sizeof(instances));
   const auto solidBuilding = render(0);
   Require(solidBuilding.at(farIdx) < unblockedFar * 0.15f,
           "Full-opacity solid buildings must cast full-distance shadows");

   std::cout << "2.5D height occlusion passed (unblocked=" << unblockedNear << '/' << unblockedFar
             << ", curb=" << curb.at(nearIdx) << '/' << curb.at(farIdx)
             << ", medium=" << medium.at(nearIdx) << '/' << medium.at(farIdx)
             << ", wall=" << wall.at(nearIdx) << '/' << wall.at(farIdx) << ")\n";

   // 5. Directional cone light test: place a single 60-degree cone emitter at the center.
   data.numMeshes.at(2) = 1;
   instances.at(0).model =
      glm::translate(glm::mat4(1.0f), {0.0f, 0.0f, 0.0f}) * glm::scale(glm::mat4(1.0f), {0.08f, 0.08f, 1.0f});
   instances.at(0).texSamples = {0.0f, 0.0f, 0.0f, 0.0f};
   instances.at(0).emissionOpacity = {10.0f, 10.0f, 10.0f, 0.0f};

   const size_t eastIdx = ((row * layout.width) + static_cast< size_t >(layout.width * 75 / 100)) * 4;
   const size_t westIdx = ((row * layout.width) + static_cast< size_t >(layout.width * 25 / 100)) * 4;
   const size_t northIdx =
      ((static_cast< size_t >(layout.height * 25 / 100) * layout.width) + (layout.width / 2)) * 4;

   // Cone pointing East (0 rad), 60-degree full angle (half-angle = 30 deg), crisp softness
   PackConeParameters(instances.at(0).model, 0.0f, glm::radians(30.0f), 0.1f);
   Upload(instanceBuffer, instances.data(), sizeof(instances));
   const auto coneEast = render(1);
   Require(coneEast.at(eastIdx) > 0.1f,
           "East-pointing cone light must strongly illuminate the East sample");
   Require(coneEast.at(westIdx) < coneEast.at(eastIdx) * 0.05f,
           "East-pointing cone light must not illuminate behind the emitter (West)");
   Require(coneEast.at(northIdx) < coneEast.at(eastIdx) * 0.05f,
           "60-degree East cone must not illuminate perpendicular direction (North)");

   // Rotate cone 180 degrees to point West (pi rad)
   PackConeParameters(instances.at(0).model, glm::radians(180.0f), glm::radians(30.0f), 0.1f);
   Upload(instanceBuffer, instances.data(), sizeof(instances));
   const auto coneWest = render(0);
   Require(coneWest.at(westIdx) > 0.1f,
           "West-pointing cone light must strongly illuminate the West sample");
   Require(coneWest.at(eastIdx) < coneWest.at(westIdx) * 0.05f,
           "West-pointing cone light must not illuminate behind the emitter (East)");

   // Omnidirectional (half-angle = 0) illuminates East and West symmetrically
   PackConeParameters(instances.at(0).model, 0.0f, 0.0f, 0.0f);
   Upload(instanceBuffer, instances.data(), sizeof(instances));
   const auto omni = render(1);
   Require(omni.at(eastIdx) > 0.1f && omni.at(westIdx) > 0.1f,
           "Omnidirectional emitter must illuminate both East and West samples");

   std::cout << "Cone light GPU test passed (east=" << coneEast.at(eastIdx) << '/'
             << coneEast.at(westIdx) << ", west=" << coneWest.at(westIdx) << '/'
             << coneWest.at(eastIdx) << ")\n";

   // 6. Hidden light-only emitter (texSamples.x = -1): emits pure untextured light in RC
   // (ignoring sprite color tint) while drawing zero pixels in the visible pass.
   data.numMeshes.at(2) = 1;
   instances.at(0).model =
      glm::translate(glm::mat4(1.0f), {0.0f, 0.0f, 0.0f})
      * glm::scale(glm::mat4(1.0f), {0.08f, 0.08f, 1.0f});
   // Tint sprite red like Editor selection; pure blue hidden emitter must still emit pure blue!
   instances.at(0).color = {0.6f, 0.0f, 0.0f, 0.8f};
   instances.at(0).texSamples = {-1.0f, 0.0f, 0.0f, 0.0f};
   instances.at(0).emissionOpacity = {0.0f, 0.0f, 10.0f, 0.0f};
   Upload(instanceBuffer, instances.data(), sizeof(instances));
   const auto hiddenIrradiance = render(0);
   Require(hiddenIrradiance.at(eastIdx + 2) > 0.1f && hiddenIrradiance.at(eastIdx) < 1e-3f,
           "Hidden light-only emitter must emit pure untextured color into Radiance Cascades");

   // Verify the visible sprite pipeline (default.vert + default.frag) culls the hidden emitter.
   {
      constexpr auto visFmt = VK_FORMAT_R16G16B16A16_SFLOAT;
      const auto visImg = Texture::CreateImage(
         width, height, 1, VK_SAMPLE_COUNT_1_BIT, visFmt, VK_IMAGE_TILING_OPTIMAL,
         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
         VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
      auto* const visView =
         Texture::CreateImageView(visImg.textureImage_, visFmt, VK_IMAGE_ASPECT_COLOR_BIT, 1);

      VkPipelineLayoutCreateInfo visLayoutInfo = {};
      visLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
      visLayoutInfo.setLayoutCount = 1;
      visLayoutInfo.pSetLayouts = &data.descriptorSetLayout;
      VkPipelineLayout visLayout = VK_NULL_HANDLE;
      vk_check_error(vkCreatePipelineLayout(Data::vk_device, &visLayoutInfo, nullptr, &visLayout),
                     "Create hidden emitter visible layout");

      const auto visBinding = Vertex::getBindingDescription();
      const auto visAttrs = Vertex::getAttributeDescriptions();
      auto* const visPipeline =
         GraphicsPipelineBuilder()
            .SetShaders("vert.spv", "frag.spv")
            .SetVertexInput(visBinding, visAttrs)
            .SetTopology(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
            .SetRasterizer(VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE)
            .SetMultisampling(VK_SAMPLE_COUNT_1_BIT)
            .SetBlendDisabled()
            .SetColorFormat(visFmt)
            .SetLayout(visLayout)
            .Build(Data::vk_device);

      auto visReadback =
         HostBuffer(static_cast< size_t >(width) * height * 8, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
      auto* const cmd = Command::BeginSingleTimeCommands();
      Command::TransitionImage(cmd, visImg.textureImage_, VK_IMAGE_LAYOUT_UNDEFINED,
                               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_NONE,
                               VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

      VkRenderingAttachmentInfo visAttach = {};
      visAttach.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
      visAttach.imageView = visView;
      visAttach.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      visAttach.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      visAttach.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      visAttach.clearValue = {};

      const VkRect2D visScissor = {.offset = {.x = 0, .y = 0},
                                   .extent = {.width = width, .height = height}};
      const VkViewport visViewport = {.x = 0.0f,
                                      .y = 0.0f,
                                      .width = static_cast< float >(width),
                                      .height = static_cast< float >(height),
                                      .minDepth = 0.0f,
                                      .maxDepth = 1.0f};
      VkRenderingInfo visRenderInfo = {};
      visRenderInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
      visRenderInfo.renderArea = visScissor;
      visRenderInfo.layerCount = 1;
      visRenderInfo.colorAttachmentCount = 1;
      visRenderInfo.pColorAttachments = &visAttach;

      vkCmdBeginRendering(cmd, &visRenderInfo);
      vkCmdSetViewport(cmd, 0, 1, &visViewport);
      vkCmdSetScissor(cmd, 0, 1, &visScissor);
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, visPipeline);
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, visLayout, 0, 1,
                              &data.descriptorSets.at(0), 0, nullptr);
      const VkDeviceSize visOffset = 0;
      vkCmdBindVertexBuffers(cmd, 0, 1, &data.vertexBuffer.at(2).buffer_, &visOffset);
      vkCmdBindIndexBuffer(cmd, data.indexBuffer.at(2).buffer_, 0, VK_INDEX_TYPE_UINT32);
      vkCmdDrawIndexed(cmd, 6, 1, 0, 0, 0);
      vkCmdEndRendering(cmd);

      Command::TransitionImage(cmd, visImg.textureImage_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                               VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
      VkBufferImageCopy visCopy = {};
      visCopy.imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                  .mipLevel = 0,
                                  .baseArrayLayer = 0,
                                  .layerCount = 1};
      visCopy.imageExtent = {.width = width, .height = height, .depth = 1};
      vkCmdCopyImageToBuffer(cmd, visImg.textureImage_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                             visReadback.buffer_, 1, &visCopy);
      Command::EndSingleTimeCommands(cmd);

      const auto* visPixels = static_cast< const uint16_t* >(visReadback.mappedMemory_);
      const size_t centerPixel =
         ((static_cast< size_t >(height / 2) * width) + (width / 2)) * 4;
      Require(glm::unpackHalf1x16(visPixels[centerPixel + 3]) == 0.0f
                 && glm::unpackHalf1x16(visPixels[centerPixel + 2]) == 0.0f,
              "Hidden light-only emitter must draw zero pixels in the visible sprite pass");

      visReadback.Destroy();
      vkDestroyPipeline(Data::vk_device, visPipeline, nullptr);
      vkDestroyPipelineLayout(Data::vk_device, visLayout, nullptr);
      vkDestroyImageView(Data::vk_device, visView, nullptr);
      vmaDestroyImage(Data::vk_hAllocator, visImg.textureImage_, visImg.allocation_);
   }

   std::cout << "Hidden light-only emitter GPU test passed (blue="
             << hiddenIrradiance.at(eastIdx + 2) << ")\n";

   // 7. Mounted (host-exit skip) & elevated direct light pass GPU tests:
   // Place an opaque cop car (opacity = 1.0) at x = -0.25 NDC and a separate building wall at
   // x = +0.25 NDC. A roof siren mounted inside the cop car must illuminate the street right
   // outside the car while still casting shadows behind the building wall, AND the cop car must
   // still block external ground-level lights.
   {
      data.viewMat = glm::mat4(1.0f);
      data.projMat = glm::mat4(1.0f);
      data.numMeshes.at(2) = 2;
      // Instance 0: opaque cop car body at x = -0.25 NDC (width 0.16, height 0.30)
      instances.at(0).model =
         glm::translate(glm::mat4(1.0f), {-0.25f, 0.0f, 0.0f})
         * glm::scale(glm::mat4(1.0f), {0.16f, 0.30f, 1.0f});
      instances.at(0).color = {1.0f, 1.0f, 1.0f, 1.0f};
      instances.at(0).texSamples = {0.0f, 0.0f, 0.0f, 0.0f};
      instances.at(0).emissionOpacity = {0.0f, 0.0f, 0.0f, 1.0f};

      // Instance 1: separate opaque building wall at x = +0.25 NDC (width 0.08, height 0.80)
      instances.at(1).model =
         glm::translate(glm::mat4(1.0f), {0.25f, 0.0f, 0.0f})
         * glm::scale(glm::mat4(1.0f), {0.08f, 0.80f, 1.0f});
      instances.at(1).color = {1.0f, 1.0f, 1.0f, 1.0f};
      instances.at(1).texSamples = {0.0f, 0.0f, 0.0f, 0.0f};
      instances.at(1).emissionOpacity = {0.0f, 0.0f, 0.0f, 1.0f};
      Upload(instanceBuffer, instances.data(), sizeof(instances));

      const size_t streetMidIdx = ((row * layout.width) + (layout.width / 2)) * 4;
      const size_t behindWallIdx =
         ((row * layout.width) + static_cast< size_t >(layout.width * 78 / 100)) * 4;
      const size_t leftOfCarIdx =
         ((row * layout.width) + static_cast< size_t >(layout.width * 22 / 100)) * 4;

      // 7a. Mounted red siren inside the opaque cop car (-0.25, 0.0)
      data.directLights.clear();
      data.directLights[0] = {
         .worldPos = {-0.25f, 0.0f},
         .worldRadius = 1.5f,
         .elevation = 0.0f,
         .color = {12.0f, 0.0f, 0.0f},
         .ignoreHostOccluder = true,
         .worldConeDir = {1.0f, 0.0f},
         .cosOuter = -2.0f,
         .cosInner = -2.0f,
      };
      const auto mounted = render(1);
      Require(mounted.at(streetMidIdx) > 0.3f && mounted.at(leftOfCarIdx) > 0.3f,
              "Mounted roof siren must exit host cop car and illuminate surrounding street");
      Require(mounted.at(behindWallIdx) < 0.05f,
              "Mounted roof siren must still be blocked by separate walls/buildings");

      // Verify 45-degree diagonal directions around the host cop car (no corner-graze shadow spikes)
      const auto carPxX = static_cast< std::ptrdiff_t >(layout.width * 375U / 1000U);
      const auto carPxY = static_cast< std::ptrdiff_t >(layout.height / 2U);
      constexpr std::array< std::pair< std::ptrdiff_t, std::ptrdiff_t >, 4 > diagOffsets = {{
         {18, 18},
         {18, -18},
         {-18, 18},
         {-18, -18},
      }};
      for (const auto& [dx, dy] : diagOffsets)
      {
         const auto sx = static_cast< size_t >(carPxX + dx);
         const auto sy = static_cast< size_t >(carPxY + dy);
         const size_t diagIdx = ((sy * layout.width) + sx) * 4U;
         Require(mounted.at(diagIdx) > 0.3f,
                 "Mounted siren must not cast diagonal corner-graze shadow spikes from host car");
      }

      // 7b. Elevated light at (0.0, 0.0) with elevation = 0.70:
      // Instance 0 = medium prop (height 0.52 -> occlusionHeight ~0.43 < 0.70) at x = -0.25
      // Instance 1 = tall wall (height 0.85 -> occlusionHeight 1.0 > 0.70) at x = +0.25
      instances.at(0).texSamples.z = PackOptionalTextureIDs(-1, 2);
      instances.at(0).emissionOpacity = {0.0f, 0.0f, 0.0f, 0.85f};
      instances.at(1).texSamples.z = PackOptionalTextureIDs(-1, 3);
      instances.at(1).emissionOpacity = {0.0f, 0.0f, 0.0f, 0.85f};
      Upload(instanceBuffer, instances.data(), sizeof(instances));

      data.directLights.clear();
      data.directLights[0] = {
         .worldPos = {0.0f, 0.0f},
         .worldRadius = 1.5f,
         .elevation = 0.70f,
         .color = {0.0f, 12.0f, 0.0f},
         .ignoreHostOccluder = false,
         .worldConeDir = {1.0f, 0.0f},
         .cosOuter = -2.0f,
         .cosInner = -2.0f,
      };
      const auto elevated = render(0);
      Require(elevated.at(leftOfCarIdx + 1) > 0.25f,
              "Elevated light must shine over shorter medium props");
      Require(elevated.at(behindWallIdx + 1) < 0.05f,
              "Elevated light must still be blocked by taller walls");

      // 7c. Verify the opaque cop car still blocks external ground-level lights
      data.directLights.clear();
      instances.at(0).model =
         glm::translate(glm::mat4(1.0f), {-0.75f, 0.0f, 0.0f})
         * glm::scale(glm::mat4(1.0f), {0.08f, 0.08f, 1.0f});
      instances.at(0).texSamples = {0.0f, 0.0f, 0.0f, 0.0f};
      instances.at(0).emissionOpacity = {10.0f, 10.0f, 10.0f, 0.0f};
      instances.at(1).model =
         glm::translate(glm::mat4(1.0f), {-0.25f, 0.0f, 0.0f})
         * glm::scale(glm::mat4(1.0f), {0.16f, 0.60f, 1.0f});
      instances.at(1).texSamples = {0.0f, 0.0f, 0.0f, 0.0f};
      instances.at(1).emissionOpacity = {0.0f, 0.0f, 0.0f, 1.0f};
      Upload(instanceBuffer, instances.data(), sizeof(instances));
      const auto externalBlocked = render(1);
      Require(externalBlocked.at(streetMidIdx) < 0.05f,
              "Opaque cop car must still block external ground-level lights");

      std::cout << "Mounted & elevated direct light GPU test passed (mountedStreet="
                << mounted.at(streetMidIdx) << ", behindWall=" << mounted.at(behindWallIdx)
                << ", elevatedOverProp=" << elevated.at(leftOfCarIdx + 1)
                << ", elevatedBehindWall=" << elevated.at(behindWallIdx + 1) << ")\n";
   }

   // 8. Dedicated 1x viewport 360-degree Fog of War + exploration memory GPU test:
   // verifies player sprite exclusion (zero gun/self shadows), low-prop exclusion, tall-wall
   // occlusion, wall front-face reveal, persistent explored memory, and reset.
   {
      const uint32_t fogW = data.fogOfWarPass.GetWidth();
      const uint32_t fogH = data.fogOfWarPass.GetHeight();
      const uint32_t fogRow = fogH / 2U;
      constexpr uint32_t expDim = FogOfWarPass::GetExploredExtent();

      auto fogReadback =
         HostBuffer(static_cast< size_t >(fogW) * fogH * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
      auto expReadback =
         HostBuffer(static_cast< size_t >(expDim) * expDim * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);

      const auto readImageR8 = [](VkImage image, uint32_t w, uint32_t h, const Buffer& buf) {
         auto* cmd = Command::BeginSingleTimeCommands();
         Command::TransitionImage(cmd, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                  VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                  VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_NONE,
                                  VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
         VkBufferImageCopy copy = {};
         copy.imageSubresource = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .mipLevel = 0,
            .baseArrayLayer = 0,
            .layerCount = 1,
         };
         copy.imageExtent = {.width = w, .height = h, .depth = 1};
         vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf.buffer_, 1,
                                &copy);
         Command::TransitionImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                  VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_NONE,
                                  VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                  VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
         Command::EndSingleTimeCommands(cmd);
         const auto* raw = static_cast< const uint8_t* >(buf.mappedMemory_);
         std::vector< float > vals(static_cast< size_t >(w) * h);
         for (size_t i = 0; i < vals.size(); ++i)
         {
            vals.at(i) = static_cast< float >(raw[i * 4]) / 255.0f;
         }
         return vals;
      };

      const auto recordFog = [&](uint32_t frame) {
         auto* cmd = Command::BeginSingleTimeCommands();
         data.fogOfWarPass.Record(cmd, data, frame);
         Command::EndSingleTimeCommands(cmd);
         return readImageR8(data.fogOfWarPass.GetVisibilityImage(frame), fogW, fogH, fogReadback);
      };

      const auto sampleRow = [](const std::vector< float >& img, uint32_t w, uint32_t r,
                                float xFrac) {
         const auto col = static_cast< size_t >(static_cast< float >(w) * xFrac);
         return img.at((static_cast< size_t >(r) * static_cast< size_t >(w)) + col);
      };

      data.directLights.clear();
      data.numMeshes.at(2) = 2;
      // Instance 0: player sprite at x = -0.50 NDC (even if blocksFov=true, excluded via playerRenderIdx).
      instances.at(0).model =
         glm::translate(glm::mat4(1.0f), {-0.50f, 0.0f, 0.0f})
         * glm::scale(glm::mat4(1.0f), {0.10f, 0.20f, 1.0f});
      instances.at(0).color = glm::vec4(1.0f);
      instances.at(0).texSamples = {0.0f, 0.0f, PackOptionalTextureIDs(-1, -1, true), 0.0f};
      instances.at(0).emissionOpacity = {0.0f, 0.0f, 0.0f, 1.0f};
      // Instance 1: explicit blocksFov=true wall at x = 0.0 NDC (height = 0.85, opacity = 0.0).
      instances.at(1).model =
         glm::translate(glm::mat4(1.0f), {0.0f, 0.0f, 0.0f})
         * glm::scale(glm::mat4(1.0f), {0.08f, 1.6f, 1.0f});
      instances.at(1).color = glm::vec4(1.0f);
      instances.at(1).texSamples = {0.0f, 0.0f, PackOptionalTextureIDs(-1, 3, true), 0.0f};
      instances.at(1).emissionOpacity = {0.0f, 0.0f, 0.0f, 0.0f};
      Upload(instanceBuffer, instances.data(), sizeof(instances));

      data.fogOfWar.active = true;
      data.fogOfWar.viewerPos = {-0.50f, 0.0f};
      data.fogOfWar.worldBounds = {-1.0f, -1.0f, 2.0f, 2.0f};
      data.fogOfWar.playerRenderIdx = 0;
      data.fogOfWar.settings = {};
      data.fogOfWar.settings.enabled = true;
      data.fogOfWar.settings.exploreMemory = true;
      data.fogOfWar.settings.viewDistance = 0.0f;
      data.fogOfWar.settings.wallRevealDepth = 0.04f;
      data.fogOfWar.settings.shadowSoftness = 0.25f;

      const auto leftView = recordFog(0);
      const float inFront = sampleRow(leftView, fogW, fogRow, 0.375f);  // x = -0.25 NDC (ahead)
      const float behindPlayer = sampleRow(leftView, fogW, fogRow, 0.08f); // x = -0.84 NDC (360-deg!)
      const float behindWall = sampleRow(leftView, fogW, fogRow, 0.75f);   // x = +0.50 NDC (occluded)
      Require(inFront > 0.95f,
              "Player sprite excluded via playerRenderIdx must never self-shadow ahead");
      Require(behindPlayer > 0.95f,
              "360-degree Fog of War must see clearly behind the player with no artificial cone");
      Require(behindWall < 0.05f, "Tall wall must cleanly block vision behind it");

      // Check explored memory: left side is explored, right side behind wall is still unexplored (0).
      const auto expAfterLeft =
         readImageR8(data.fogOfWarPass.GetExploredImage(), expDim, expDim, expReadback);
      Require(sampleRow(expAfterLeft, expDim, expDim / 2U, 0.375f) > 0.90f,
              "Seen area must be recorded in persistent explored memory");
      Require(sampleRow(expAfterLeft, expDim, expDim / 2U, 0.75f) < 0.05f,
              "Unseen area behind wall must remain unexplored (pitch black)");

      // Move player to right side of wall (x = +0.50 NDC): right side becomes visible,
      // left side is now occluded (curVis = 0) YET stays remembered in explored memory!
      data.fogOfWar.viewerPos = {0.50f, 0.0f};
      const auto rightView = recordFog(1);
      Require(sampleRow(rightView, fogW, fogRow, 0.75f) > 0.95f,
              "Right side must be visible when player moves there");
      Require(sampleRow(rightView, fogW, fogRow, 0.375f) < 0.05f,
              "Left side must be out of current LOS when wall is between player and left side");

      const auto expAfterBoth =
         readImageR8(data.fogOfWarPass.GetExploredImage(), expDim, expDim, expReadback);
      Require(sampleRow(expAfterBoth, expDim, expDim / 2U, 0.375f) > 0.90f
                 && sampleRow(expAfterBoth, expDim, expDim / 2U, 0.75f) > 0.90f,
              "Persistent exploration memory must retain previously seen areas after leaving LOS");

      // Sprite with blocksFov = false (default) must NEVER block FOV even if lighting opacity = 1.0!
      instances.at(1).texSamples = {0.0f, 0.0f, PackOptionalTextureIDs(-1, 3, false), 0.0f};
      instances.at(1).emissionOpacity = {0.0f, 0.0f, 0.0f, 1.0f};
      Upload(instanceBuffer, instances.data(), sizeof(instances));
      const auto nonBlockingView = recordFog(0);
      Require(sampleRow(nonBlockingView, fogW, fogRow, 0.375f) > 0.95f,
              "Sprites without Blocks FOV checked must not block Fog of War regardless of opacity");

      // ResetExplored() clears explored memory back to 0.
      data.fogOfWar.active = false;
      data.fogOfWarPass.ResetExplored();
      {
         auto* cmd = Command::BeginSingleTimeCommands();
         data.fogOfWarPass.Record(cmd, data, 1);
         Command::EndSingleTimeCommands(cmd);
      }
      const auto expReset =
         readImageR8(data.fogOfWarPass.GetExploredImage(), expDim, expDim, expReadback);
      Require(sampleRow(expReset, expDim, expDim / 2U, 0.375f) < 0.01f
                 && sampleRow(expReset, expDim, expDim / 2U, 0.75f) < 0.01f,
              "ResetExplored must clear persistent exploration memory back to black");

      fogReadback.Destroy();
      expReadback.Destroy();
      std::cout << "Fog of War 360 + explored memory GPU test passed (front=" << inFront
                << ", rear360=" << behindPlayer << ", behindWall=" << behindWall << ")\n";
   }

   readback.Destroy();
   vkDestroyDescriptorPool(Data::vk_device, data.descriptorPool, nullptr);
   data.radianceCascades.Destroy();
   data.fogOfWarPass.Destroy();
   vkDestroyDescriptorSetLayout(Data::vk_device, data.descriptorSetLayout, nullptr);
   data.vertexBuffer.at(2).Destroy();
   data.indexBuffer.at(2).Destroy();
   uniformBuffer.Destroy();
   instanceBuffer.Destroy();
   vkDestroySampler(Data::vk_device, sampler, nullptr);
   for (const auto& tex : textures)
   {
      vkDestroyImageView(Data::vk_device, tex.view, nullptr);
      vmaDestroyImage(Data::vk_hAllocator, tex.image.textureImage_, tex.image.allocation_);
   }
}
} // namespace

int
main()
try
{
   const uint32_t apiVersion = QueryInstanceApiVersion();
   VkApplicationInfo application = {};
   application.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
   application.apiVersion = apiVersion;
   uint32_t count = 0;
   vkEnumerateInstanceLayerProperties(&count, nullptr);
   std::vector< VkLayerProperties > layers(count);
   vkEnumerateInstanceLayerProperties(&count, layers.data());
   const char* validationLayer = "VK_LAYER_KHRONOS_validation";
   const bool validation = std::ranges::any_of(layers, [&](const auto& layer) {
      return strcmp(std::data(layer.layerName), validationLayer) == 0;
   });
   std::vector< const char* > instanceExtensions;
   if (validation)
   {
      instanceExtensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
   }
   VkInstanceCreateInfo instanceInfo = {};
   instanceInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
   instanceInfo.pApplicationInfo = &application;
#ifdef VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME
   if (GetSupportedExtensions().contains(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME))
   {
      instanceExtensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
      instanceInfo.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
   }
#endif
   instanceInfo.enabledLayerCount = validation ? 1u : 0u;
   instanceInfo.ppEnabledLayerNames = &validationLayer;
   instanceInfo.enabledExtensionCount = static_cast< uint32_t >(instanceExtensions.size());
   instanceInfo.ppEnabledExtensionNames =
      instanceExtensions.empty() ? nullptr : instanceExtensions.data();
   VkValidationFeatureEnableEXT const sync =
      VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
   VkValidationFeaturesEXT validationFeatures = {};
   validationFeatures.sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT;
   validationFeatures.enabledValidationFeatureCount = 1;
   validationFeatures.pEnabledValidationFeatures = &sync;
   instanceInfo.pNext = validation ? &validationFeatures : nullptr;
   if (vkCreateInstance(&instanceInfo, nullptr, &Data::vk_instance) != VK_SUCCESS)
   {
      std::cout << "SKIP: No Vulkan runtime\n";
      return 77;
   }
   VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
   if (validation)
   {
      VkDebugUtilsMessengerCreateInfoEXT info = {};
      info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
      info.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
      info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT
                         | VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT;
      info.pfnUserCallback = ValidationCallback;
      messenger = CreateDebugUtilsMessenger(Data::vk_instance, info);
   }
   count = 0;
   if (vkEnumeratePhysicalDevices(Data::vk_instance, &count, nullptr) != VK_SUCCESS || count == 0)
   {
      DestroyDebugUtilsMessenger(Data::vk_instance, messenger);
      vkDestroyInstance(Data::vk_instance, nullptr);
      std::cout << "SKIP: No Vulkan device\n";
      return 77;
   }
   std::vector< VkPhysicalDevice > devices(count);
   if (vkEnumeratePhysicalDevices(Data::vk_instance, &count, devices.data()) != VK_SUCCESS
       || devices.empty() || devices.front() == VK_NULL_HANDLE)
   {
      DestroyDebugUtilsMessenger(Data::vk_instance, messenger);
      vkDestroyInstance(Data::vk_instance, nullptr);
      std::cout << "SKIP: No Vulkan device\n";
      return 77;
   }
   Data::vk_physicalDevice = devices.front();
   vkGetPhysicalDeviceQueueFamilyProperties(Data::vk_physicalDevice, &count, nullptr);
   std::vector< VkQueueFamilyProperties > queues(count);
   vkGetPhysicalDeviceQueueFamilyProperties(Data::vk_physicalDevice, &count, queues.data());
   uint32_t family = 0;
   while (family < count
          && (queues.at(family).queueFlags
              & (VkQueueFlags{VK_QUEUE_GRAPHICS_BIT} | VK_QUEUE_COMPUTE_BIT))
                != (VkQueueFlags{VK_QUEUE_GRAPHICS_BIT} | VK_QUEUE_COMPUTE_BIT))
   {
      ++family;
   }
   Require(family < count, "No graphics/compute queue");
   const float priority = 1.0f;
   VkDeviceQueueCreateInfo queueInfo = {};
   queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
   queueInfo.queueFamilyIndex = family;
   queueInfo.queueCount = 1;
   queueInfo.pQueuePriorities = &priority;
   VkPhysicalDeviceVulkan13Features vulkan13Features = {};
   vulkan13Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
   vulkan13Features.dynamicRendering = VK_TRUE;
   vulkan13Features.synchronization2 = VK_TRUE;

   VkPhysicalDeviceVulkan12Features vulkan12Features = {};
   vulkan12Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
   vulkan12Features.pNext = &vulkan13Features;
   vulkan12Features.descriptorBindingPartiallyBound = VK_TRUE;
   vulkan12Features.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
   vulkan12Features.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;

   VkPhysicalDeviceFeatures deviceFeatures = {};
   deviceFeatures.independentBlend = VK_TRUE;

   std::vector< const char* > deviceExtensions;
   if (HasDeviceExtension(Data::vk_physicalDevice, PORTABILITY_SUBSET_EXTENSION))
   {
      deviceExtensions.push_back(PORTABILITY_SUBSET_EXTENSION);
   }

   VkDeviceCreateInfo deviceInfo = {};
   deviceInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
   deviceInfo.pNext = &vulkan12Features;
   deviceInfo.queueCreateInfoCount = 1;
   deviceInfo.pQueueCreateInfos = &queueInfo;
   deviceInfo.pEnabledFeatures = &deviceFeatures;
   deviceInfo.enabledExtensionCount = static_cast< uint32_t >(deviceExtensions.size());
   deviceInfo.ppEnabledExtensionNames =
      deviceExtensions.empty() ? nullptr : deviceExtensions.data();
   vk_check_error(vkCreateDevice(Data::vk_physicalDevice, &deviceInfo, nullptr, &Data::vk_device),
                  "Create test device");
   vkGetDeviceQueue(Data::vk_device, family, 0, &Data::vk_graphicsQueue);
   VmaAllocatorCreateInfo allocatorInfo = {};
   allocatorInfo.instance = Data::vk_instance;
   allocatorInfo.physicalDevice = Data::vk_physicalDevice;
   allocatorInfo.device = Data::vk_device;
   allocatorInfo.vulkanApiVersion = apiVersion;
   vk_check_error(vmaCreateAllocator(&allocatorInfo, &Data::vk_hAllocator),
                  "Create test allocator");
   VkCommandPoolCreateInfo poolInfo = {};
   poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
   poolInfo.queueFamilyIndex = family;
   poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
   vk_check_error(vkCreateCommandPool(Data::vk_device, &poolInfo, nullptr, &Data::commandPool),
                  "Create test command pool");
   RunScene(128, 96);
   RunScene(131, 99);
   RunScene(1920, 1080);
   RunHeightOcclusionTest();
   vmaDestroyAllocator(Data::vk_hAllocator);
   vkDestroyCommandPool(Data::vk_device, Data::commandPool, nullptr);
   vkDestroyDevice(Data::vk_device, nullptr);
   DestroyDebugUtilsMessenger(Data::vk_instance, messenger);
   vkDestroyInstance(Data::vk_instance, nullptr);
   Require(validationErrors == 0, "Vulkan validation errors occurred");
   std::cout << "Radiance cascades GPU tests passed (validation "
             << (validation ? "enabled" : "unavailable") << ")\n";
}
catch (const std::exception& error)
{
   std::cerr << error.what() << '\n';
   return EXIT_FAILURE;
}
catch (...)
{
   std::cerr << "Unexpected exception\n";
   return EXIT_FAILURE;
}
