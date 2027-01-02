
#include "renderer.hpp"
#include "application.hpp"
#include "core/config.hpp"
#include "buffer.hpp"
#include "command.hpp"
#include "helpers.hpp"
#include "logger/logger.hpp"
#include "pipeline_builder.hpp"
#include "shader.hpp"
#include "texture.hpp"
#include "utils/assert.hpp"
#include "utils/file_manager.hpp"
#include "utils/profiler.hpp"
#include "vulkan_common.hpp"


#include <vk_mem_alloc.h>

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_access.hpp>
#include <glm/gtx/transform.hpp>

#include <array>
#include <bitset>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace looper::renderer {

namespace {
bool initialized_ = false;

bool updateVertexBuffer_ = false;
std::bitset< NUM_LAYERS > renderLayersChanged_ = {};

VkDebugUtilsMessengerEXT debugMessenger_ = VK_NULL_HANDLE;

VkQueue presentQueue_ = {};

std::vector< VkSemaphore > imageAvailableSemaphores_ = {};

ApplicationType boundApplication_ = {};

std::vector< VkFence > inFlightFences_ = {};

template < typename ShaderType, typename VertexType >
void
CreatePipeline(std::string_view vertexShader, std::string_view fragmentShader, PrimitiveType type)
{
   auto& renderData = Data::renderData_.at(GetCurrentlyBoundType());

   // Create switch in future if we support more types
   auto& pipeLineLayout =
      type == PrimitiveType::LINE ? EditorData::linePipelineLayout_ : renderData.pipelineLayout;

   auto& pipeline = type == PrimitiveType::LINE ? EditorData::linePipeline_ : renderData.pipeline;

   VkPipelineLayoutCreateInfo pipelineLayoutInfo = {};
   pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   if constexpr (ShaderType::HAS_DESCRIPTORS)
   {
      pipelineLayoutInfo.setLayoutCount = 1;
      pipelineLayoutInfo.pSetLayouts = &renderData.descriptorSetLayout;
   }

   const VkPushConstantRange pushConstantRange = {
      .stageFlags = ShaderType::SHADER_STAGE_FLAGS,
      .offset = 0,
      .size = sizeof(typename ShaderType::PushConstants),
   };
   if constexpr (ShaderType::HAS_PUSHCONSTANTS)
   {
      pipelineLayoutInfo.pushConstantRangeCount = 1;
      pipelineLayoutInfo.pPushConstantRanges = &pushConstantRange;
   }

   vk_check_error(
      vkCreatePipelineLayout(Data::vk_device, &pipelineLayoutInfo, nullptr, &pipeLineLayout),
      "failed to create pipeline layout!");

   const auto bindingDescription = VertexType::getBindingDescription();
   const auto attributeDescriptions = VertexType::getAttributeDescriptions();

   auto builder = GraphicsPipelineBuilder()
                     .SetShaders(vertexShader, fragmentShader)
                     .SetVertexInput(bindingDescription, attributeDescriptions)
                     .SetTopology(ShaderType::TOPOLOGY)
                     .SetRasterizer(VK_CULL_MODE_BACK_BIT, VK_FRONT_FACE_CLOCKWISE)
                     .SetMultisampling(renderer::Data::msaaSamples)
                     .SetDepthTest(true, true, VK_COMPARE_OP_LESS_OR_EQUAL)
                     .SetAlphaBlend(VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                    VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO)
                     .SetColorFormat(renderData.swapChainImageFormat)
                     .SetDepthFormat(renderData.depthImageFormat)
                     .SetLayout(pipeLineLayout);

   if (type == PrimitiveType::LINE)
   {
      builder.SetLineWidth(Data::wideLinesSupported_ ? 2.0f : 1.0f);
   }

   pipeline = builder.Build(Data::vk_device, renderData.pipelineCache);
}

template < auto INDICES_PER_OBJECT >
Buffer
CreateIndexBuffer(const size_t numObjects)
{
   if (!numObjects)
   {
      return {};
   }

   std::vector< IndexType > indices(numObjects * static_cast< size_t >(INDICES_PER_OBJECT));

   IndexType offset = 0;
   for (uint32_t i = 0; i < indices.size(); i += INDICES_PER_OBJECT)
   {
      if constexpr (INDICES_PER_OBJECT == INDICES_PER_SPRITE)
      {
         indices.at(i + 0) = offset + 0;
         indices.at(i + 1) = offset + 1;
         indices.at(i + 2) = offset + 2;

         indices.at(i + 3) = offset + 0;
         indices.at(i + 4) = offset + 2;
         indices.at(i + 5) = offset + 3;

         offset += 4;
      }
      else
      {
         indices.at(i + 0) = offset + 0;
         indices.at(i + 1) = offset + 1;

         offset += 2;
      }
   }

   const VkDeviceSize bufferSize = sizeof(indices.at(0)) * indices.size();

   auto indexBuffer = Buffer::CreateBuffer(
      bufferSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

   indexBuffer.CopyDataWithStaging(indices.data(), static_cast< size_t >(bufferSize));

   return indexBuffer;
}


void
CreateInstance()
{
   bool enableValidation = false;
   [[maybe_unused]] VkDebugUtilsMessengerCreateInfoEXT debugCreateInfo = {};
   if constexpr (ENABLE_VALIDATION)
   {
      enableValidation = CheckValidationLayerSupport();
      if (!enableValidation)
      {
         Logger::Warn("VK_LAYER_KHRONOS_validation unavailable. Continuing without Vulkan validation.");
      }
   }

   const uint32_t instanceApiVersion = QueryInstanceApiVersion();

   VkApplicationInfo appInfo = {};
   appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
   appInfo.pApplicationName = "looper";
   appInfo.applicationVersion = VK_MAKE_VERSION(0, 0, 1);
   appInfo.apiVersion = instanceApiVersion;

   VkInstanceCreateInfo createInfo = {};
   createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
   createInfo.pApplicationInfo = &appInfo;

   const auto extensions = GetRequiredExtensions(enableValidation);
   createInfo.enabledExtensionCount = static_cast< uint32_t >(extensions.size());
   createInfo.ppEnabledExtensionNames = extensions.data();
#ifdef VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME
   if (std::ranges::any_of(extensions, [](const char* extension) {
          return std::string_view(extension) == VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
       }))
   {
      createInfo.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
   }
#endif

   if constexpr (ENABLE_VALIDATION)
   {
      if (enableValidation)
      {
         createInfo.enabledLayerCount = static_cast< uint32_t >(VALIDATION_LAYERS.size());
         createInfo.ppEnabledLayerNames = VALIDATION_LAYERS.data();

         PopulateDebugMessengerCreateInfo(debugCreateInfo);
         createInfo.pNext = static_cast< void* >(&debugCreateInfo);
      }
   }

   vk_check_error(vkCreateInstance(&createInfo, nullptr, &Data::vk_instance),
                  "instance not created properly!");

   Data::vulkanApiVersion_ = instanceApiVersion;
   if constexpr (ENABLE_VALIDATION)
   {
      if (enableValidation)
      {
         debugMessenger_ = CreateDebugUtilsMessenger(Data::vk_instance, debugCreateInfo);
      }
   }
}

void
CreateDevice()
{
   uint32_t deviceCount = 0;
   vkEnumeratePhysicalDevices(Data::vk_instance, &deviceCount, nullptr);
   utils::Assert(deviceCount > 0, "failed to find GPUs with Vulkan support!");

   std::vector< VkPhysicalDevice > devices(deviceCount);
   vkEnumeratePhysicalDevices(Data::vk_instance, &deviceCount, devices.data());

   Data::vk_physicalDevice =
      SelectPhysicalDevice(devices, Data::renderData_[boundApplication_].surface);
   utils::Assert(Data::vk_physicalDevice != VK_NULL_HANDLE, "Unable to find suitable device!");

   VkPhysicalDeviceProperties deviceProps = {};
   vkGetPhysicalDeviceProperties(Data::vk_physicalDevice, &deviceProps);
   Logger::Info("Device found! Using {} (Vulkan {}.{}.{})", deviceProps.deviceName,
                VK_API_VERSION_MAJOR(deviceProps.apiVersion),
                VK_API_VERSION_MINOR(deviceProps.apiVersion),
                VK_API_VERSION_PATCH(deviceProps.apiVersion));

   const uint32_t deviceApiCap =
#ifdef VK_API_VERSION_1_4
      deviceProps.apiVersion >= VK_API_VERSION_1_4 ? VK_API_VERSION_1_4 : VK_API_VERSION_1_3;
#else
      VK_API_VERSION_1_3;
#endif
   Data::vulkanApiVersion_ = std::min(Data::vulkanApiVersion_, deviceApiCap);
   renderer::Data::msaaSamples = GetMaxUsableSampleCount(Data::vk_physicalDevice);

   const auto indices_ =
      FindQueueFamilies(Data::vk_physicalDevice, Data::renderData_[boundApplication_].surface);

   std::vector< VkDeviceQueueCreateInfo > queueCreateInfos = {};
   const std::set< uint32_t > uniqueQueueFamilies = {
      indices_.graphicsFamily,
      indices_.presentFamily,
   };

   constexpr float queuePriority = 1.0f;
   for (const auto queueFamily : uniqueQueueFamilies)
   {
      VkDeviceQueueCreateInfo queueCreateInfo = {};
      queueCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
      queueCreateInfo.queueFamilyIndex = queueFamily;
      queueCreateInfo.queueCount = 1;
      queueCreateInfo.pQueuePriorities = &queuePriority;

      queueCreateInfos.push_back(queueCreateInfo);
   }

   VkPhysicalDeviceVulkan13Features deviceFeatures_13 = {};
   deviceFeatures_13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
   deviceFeatures_13.dynamicRendering = VK_TRUE;
   deviceFeatures_13.synchronization2 = VK_TRUE;

   VkPhysicalDeviceVulkan12Features deviceFeatures_12 = {};
   deviceFeatures_12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
   deviceFeatures_12.pNext = &deviceFeatures_13;
   deviceFeatures_12.descriptorBindingPartiallyBound = VK_TRUE;
   deviceFeatures_12.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
   deviceFeatures_12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;

   VkPhysicalDeviceVulkan11Features deviceFeatures_11 = {};
   deviceFeatures_11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
   deviceFeatures_11.pNext = &deviceFeatures_12;
   deviceFeatures_11.shaderDrawParameters = VK_TRUE;

   VkPhysicalDeviceFeatures supportedDeviceFeatures = {};
   vkGetPhysicalDeviceFeatures(Data::vk_physicalDevice, &supportedDeviceFeatures);
   Data::wideLinesSupported_ = supportedDeviceFeatures.wideLines == VK_TRUE;

   VkPhysicalDeviceFeatures deviceFeatures = {};
   deviceFeatures.samplerAnisotropy = VK_TRUE;
   deviceFeatures.wideLines = Data::wideLinesSupported_ ? VK_TRUE : VK_FALSE;
   deviceFeatures.independentBlend = VK_TRUE;

   VkDeviceCreateInfo createInfo = {};
   createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
   createInfo.pNext = &deviceFeatures_11;

   createInfo.queueCreateInfoCount = static_cast< uint32_t >(queueCreateInfos.size());
   createInfo.pQueueCreateInfos = queueCreateInfos.data();

   createInfo.pEnabledFeatures = &deviceFeatures;

   const auto deviceExtensions = GetRequiredDeviceExtensions(Data::vk_physicalDevice);
   createInfo.enabledExtensionCount = static_cast< uint32_t >(deviceExtensions.size());
   createInfo.ppEnabledExtensionNames = deviceExtensions.data();

   vk_check_error(vkCreateDevice(Data::vk_physicalDevice, &createInfo, nullptr, &Data::vk_device),
                  "failed to create logical device!");

   vkGetDeviceQueue(Data::vk_device, indices_.graphicsFamily, 0, &Data::vk_graphicsQueue);
   vkGetDeviceQueue(Data::vk_device, indices_.presentFamily, 0, &presentQueue_);
}

void
CreateSwapchain()
{
   auto& renderData = Data::renderData_.at(boundApplication_);

   const auto swapChainSupport = QuerySwapChainSupport(Data::vk_physicalDevice, renderData.surface);
   const auto surfaceFormat = ChooseSwapSurfaceFormat(swapChainSupport.formats);
   const auto presentMode = ChooseSwapPresentMode(swapChainSupport.presentModes);
   const auto extent = ChooseSwapExtent(swapChainSupport.capabilities, renderData.windowHandle);

   utils::Assert(extent.height > 0 and extent.width > 0, "Incorrect extent!");

   uint32_t imageCount = swapChainSupport.capabilities.minImageCount + 1;
   if (swapChainSupport.capabilities.maxImageCount > 0
       && imageCount > swapChainSupport.capabilities.maxImageCount)
   {
      imageCount = swapChainSupport.capabilities.maxImageCount;
   }

   VkSwapchainCreateInfoKHR swapChainCreateInfo = {
      .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
      .pNext = {},
      .flags = {},
      .surface = renderData.surface,
      .minImageCount = imageCount,
      .imageFormat = surfaceFormat.format,
      .imageColorSpace = surfaceFormat.colorSpace,
      .imageExtent = extent,
      .imageArrayLayers = 1,
      .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
      .imageSharingMode = {},
      .queueFamilyIndexCount = {},
      .pQueueFamilyIndices = {},
      .preTransform = swapChainSupport.capabilities.currentTransform,
      .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
      .presentMode = {},
      .clipped = {},
      .oldSwapchain = {},
   };

   const auto indicesSecond = FindQueueFamilies(Data::vk_physicalDevice, renderData.surface);
   const auto queueFamilyIndices =
      std::to_array({indicesSecond.graphicsFamily, indicesSecond.presentFamily});

   if (indicesSecond.graphicsFamily != indicesSecond.presentFamily)
   {
      swapChainCreateInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
      swapChainCreateInfo.queueFamilyIndexCount = 2;
      swapChainCreateInfo.pQueueFamilyIndices = queueFamilyIndices.data();
   }
   else
   {
      swapChainCreateInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
   }

   swapChainCreateInfo.presentMode = presentMode;
   swapChainCreateInfo.clipped = VK_TRUE;

   VkPhysicalDeviceProperties deviceProps = {};
   vkGetPhysicalDeviceProperties(Data::vk_physicalDevice, &deviceProps);
   const std::string_view presentModeLabel = [presentMode]() -> std::string_view {
      switch (presentMode)
      {
         case VK_PRESENT_MODE_IMMEDIATE_KHR:
            return "IMMEDIATE";
         case VK_PRESENT_MODE_MAILBOX_KHR:
            return "MAILBOX";
         case VK_PRESENT_MODE_FIFO_RELAXED_KHR:
            return "FIFO Relaxed";
         case VK_PRESENT_MODE_FIFO_KHR:
         default:
            return "FIFO (VSync)";
      }
   }();
   Profiler::SetGpuInfo(std::string_view(static_cast< const char* >(deviceProps.deviceName)),
                        presentModeLabel);

   vk_check_error(
      vkCreateSwapchainKHR(Data::vk_device, &swapChainCreateInfo, nullptr, &renderData.swapChain),
      "failed to create swap chain!");

   vkGetSwapchainImagesKHR(Data::vk_device, renderData.swapChain, &imageCount, nullptr);
   renderData.swapChainImages.resize(imageCount);
   vkGetSwapchainImagesKHR(Data::vk_device, renderData.swapChain, &imageCount,
                           renderData.swapChainImages.data());

   // Reacquiring an image guarantees its previous presentation has consumed the semaphore.
   VkSemaphoreCreateInfo semaphoreInfo = {};
   semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
   renderData.renderFinishedSemaphores.resize(imageCount);
   for (auto& semaphore : renderData.renderFinishedSemaphores)
   {
      vk_check_error(vkCreateSemaphore(Data::vk_device, &semaphoreInfo, nullptr, &semaphore),
                     "Failed to create presentation semaphore!");
   }

   renderData.swapChainImageFormat = surfaceFormat.format;
   renderData.swapChainExtent = extent;
   renderData.windowSize_ = {static_cast< int32_t >(extent.width),
                             static_cast< int32_t >(extent.height)};
   renderData.cascadeLayout =
      GetCascadeLayout(extent.width, extent.height, GetConfig().lighting.maxResolution);
}

void
CreateColorResources()
{
   auto& renderData = Data::renderData_.at(boundApplication_);
   if (renderer::Data::msaaSamples == VK_SAMPLE_COUNT_1_BIT)
   {
      renderData.colorImage = VK_NULL_HANDLE;
      renderData.colorImageAllocation = VK_NULL_HANDLE;
      renderData.colorImageView = VK_NULL_HANDLE;
      return;
   }

   auto const image = Texture::CreateImage(
      renderData.swapChainExtent.width, renderData.swapChainExtent.height, 1,
      renderer::Data::msaaSamples, renderData.swapChainImageFormat, VK_IMAGE_TILING_OPTIMAL,
      VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

   renderData.colorImage = image.textureImage_;
   renderData.colorImageAllocation = image.allocation_;
   renderData.colorImageView = Texture::CreateImageView(
      renderData.colorImage, renderData.swapChainImageFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1);
}

void
CreateDepthResources()
{
   const auto depthFormat = FindDepthFormat();
   auto& renderData = Data::renderData_.at(boundApplication_);
   renderData.depthImageFormat = depthFormat;

   const auto image = Texture::CreateImage(
      renderData.swapChainExtent.width, renderData.swapChainExtent.height, 1,
      renderer::Data::msaaSamples, depthFormat, VK_IMAGE_TILING_OPTIMAL,
      VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

   renderData.depthImage = image.textureImage_;
   renderData.depthImageAllocation = image.allocation_;
   renderData.depthImageView =
      Texture::CreateImageView(renderData.depthImage, depthFormat, VK_IMAGE_ASPECT_DEPTH_BIT, 1);
}

void
CreateImageViews()
{
   auto& renderData = Data::renderData_.at(boundApplication_);

   renderData.swapChainImageViews.resize(renderData.swapChainImages.size());

   for (uint32_t i = 0; i < renderData.swapChainImages.size(); i++)
   {
      renderData.swapChainImageViews.at(i) =
         Texture::CreateImageView(renderData.swapChainImages.at(i), renderData.swapChainImageFormat,
                                  VK_IMAGE_ASPECT_COLOR_BIT, 1);
   }
}

void
CreateCommandPool()
{
   if (Data::commandPool != VK_NULL_HANDLE)
   {
      return;
   }
   auto const queueFamilyIndicesTwo =
      FindQueueFamilies(Data::vk_physicalDevice, Data::renderData_[boundApplication_].surface);

   VkCommandPoolCreateInfo poolInfo = {};
   poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
   poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
   poolInfo.queueFamilyIndex = queueFamilyIndicesTwo.graphicsFamily;

   vk_check_error(vkCreateCommandPool(Data::vk_device, &poolInfo, nullptr, &Data::commandPool),
                  "Failed to create command pool!");
}
} // namespace

void
CreateCommandBuffers(Application* app, uint32_t imageIndex)
{
   auto& renderData = Data::renderData_.at(boundApplication_);

   if (Data::commandBuffers.empty())
   {
      Data::commandBuffers.resize(MAX_FRAMES_IN_FLIGHT);

      VkCommandBufferAllocateInfo allocInfo{};
      allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      allocInfo.commandPool = Data::commandPool;
      allocInfo.commandBufferCount = static_cast< uint32_t >(Data::commandBuffers.size());

      vk_check_error(
         vkAllocateCommandBuffers(Data::vk_device, &allocInfo, Data::commandBuffers.data()),
         "failed to allocate command buffers!");
   }

   VkCommandBufferBeginInfo beginInfo = {};
   beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;

   auto* cmdBuffer = Data::commandBuffers.at(Data::currentFrame_);
   vk_check_error(vkResetCommandBuffer(cmdBuffer, 0), "Failed to reset frame command buffer");
   vk_check_error(vkBeginCommandBuffer(cmdBuffer, &beginInfo), "");

   renderData.gpuProfiler.BeginFrame(cmdBuffer, Data::currentFrame_);
   {
      const GpuProfiler::ScopedPass frameGpuPass(&renderData.gpuProfiler, cmdBuffer,
                                                 Data::currentFrame_, "GPU Frame Total");

      renderData.radianceCascades.Record(cmdBuffer, renderData, Data::currentFrame_,
                                         &renderData.gpuProfiler);
      renderData.fogOfWarPass.Record(cmdBuffer, renderData, Data::currentFrame_,
                                     &renderData.gpuProfiler);

      {
         const GpuProfiler::ScopedPass mainRenderPass(&renderData.gpuProfiler, cmdBuffer,
                                                      Data::currentFrame_, "Main Render Pass");

         const bool useMsaa = Data::msaaSamples != VK_SAMPLE_COUNT_1_BIT;
         std::array< VkImageMemoryBarrier2, 3 > beginBarriers = {};
         size_t barrierCount = 0;
         beginBarriers.at(barrierCount++) = Command::MakeImageBarrier(
            renderData.swapChainImages.at(imageIndex), VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_NONE,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

         if (useMsaa)
         {
            beginBarriers.at(barrierCount++) = Command::MakeImageBarrier(
               renderData.colorImage, VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
         }

         beginBarriers.at(barrierCount++) = Command::MakeImageBarrier(
            renderData.depthImage, VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT
               | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT
               | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT
               | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            DepthAspectMask(renderData.depthImageFormat));

         Command::PipelineBarrier(cmdBuffer,
                                  std::span< const VkImageMemoryBarrier2 >(beginBarriers.data(),
                                                                           barrierCount));

         VkRenderingAttachmentInfo colorAttachment = {};
         colorAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
         colorAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
         colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
         colorAttachment.clearValue.color = {{0.3f, 0.5f, 0.1f, 1.0f}};
         if (useMsaa)
         {
            colorAttachment.imageView = renderData.colorImageView;
            colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            colorAttachment.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
            colorAttachment.resolveImageView = renderData.swapChainImageViews.at(imageIndex);
            colorAttachment.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
         }
         else
         {
            colorAttachment.imageView = renderData.swapChainImageViews.at(imageIndex);
            colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            colorAttachment.resolveMode = VK_RESOLVE_MODE_NONE;
         }

         VkRenderingAttachmentInfo depthAttachment = {};
         depthAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
         depthAttachment.imageView = renderData.depthImageView;
         depthAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
         depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
         depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
         depthAttachment.clearValue.depthStencil = {.depth = 1.0f, .stencil = 0};

         VkRenderingInfo renderingInfo = {};
         renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
         renderingInfo.renderArea.offset = {.x = 0, .y = 0};
         renderingInfo.renderArea.extent = renderData.swapChainExtent;
         renderingInfo.layerCount = 1;
         renderingInfo.colorAttachmentCount = 1;
         renderingInfo.pColorAttachments = &colorAttachment;
         renderingInfo.pDepthAttachment = &depthAttachment;

         vkCmdBeginRendering(cmdBuffer, &renderingInfo);

         VkViewport viewport = {};
         viewport.width = static_cast< float >(renderData.swapChainExtent.width);
         viewport.height = static_cast< float >(renderData.swapChainExtent.height);
         viewport.minDepth = 0.0f;
         viewport.maxDepth = 1.0f;

         vkCmdSetViewport(cmdBuffer, 0, 1, &viewport);

         VkRect2D scissor = {};
         scissor.extent.width = renderData.swapChainExtent.width;
         scissor.extent.height = renderData.swapChainExtent.height;
         scissor.offset.x = 0;
         scissor.offset.y = 0;

         vkCmdSetScissor(cmdBuffer, 0, 1, &scissor);

         app->Render(cmdBuffer);

         vkCmdEndRendering(cmdBuffer);

         Command::TransitionImage(cmdBuffer, renderData.swapChainImages.at(imageIndex),
                                  VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                  VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                                  VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                  VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                                  VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE);
      }
   }
   vk_check_error(vkEndCommandBuffer(cmdBuffer), "");
}


namespace {
uint32_t
ComputeLayerSpriteCapacity(uint32_t spriteCount)
{
   uint32_t capacity = 256U;
   while (capacity < spriteCount && capacity < MAX_SPRITES_PER_LAYER)
   {
      capacity *= 2U;
   }
   return std::min(capacity, MAX_SPRITES_PER_LAYER);
}

void
UploadBufferRegion(const Buffer& dstBuffer, const void* srcData, VkDeviceSize copyBytes)
{
   if (copyBytes == 0U || dstBuffer.buffer_ == VK_NULL_HANDLE)
   {
      return;
   }

   dstBuffer.CopyDataWithStaging(srcData, static_cast< size_t >(copyBytes));
}

void
EnsureLayerQuadBuffers(RenderData& renderData, size_t layer)
{
   const uint32_t spriteCount = renderData.numMeshes.at(layer);
   if (spriteCount == 0U)
   {
      return;
   }

   if (!inFlightFences_.empty())
   {
      WaitForFence(GetNextFrame());
   }

   const uint32_t capacity = ComputeLayerSpriteCapacity(spriteCount);

   const VkDeviceSize requiredVertexBytes =
      static_cast< VkDeviceSize >(spriteCount) * VERTICES_PER_SPRITE * sizeof(Vertex);
   const VkDeviceSize capacityVertexBytes =
      static_cast< VkDeviceSize >(capacity) * VERTICES_PER_SPRITE * sizeof(Vertex);

   auto& vertexBuffer = renderData.vertexBuffer.at(layer);
   if (vertexBuffer.buffer_ == VK_NULL_HANDLE || vertexBuffer.bufferSize_ < requiredVertexBytes)
   {
      vertexBuffer.Destroy();
      vertexBuffer = Buffer::CreateBuffer(
         capacityVertexBytes,
         VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
         VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   }
   UploadBufferRegion(vertexBuffer, renderData.vertices.at(layer).data(), requiredVertexBytes);

   const VkDeviceSize requiredIndexBytes =
      static_cast< VkDeviceSize >(spriteCount) * INDICES_PER_SPRITE * sizeof(IndexType);
   auto& indexBuffer = renderData.indexBuffer.at(layer);
   if (indexBuffer.buffer_ == VK_NULL_HANDLE || indexBuffer.bufferSize_ < requiredIndexBytes)
   {
      indexBuffer.Destroy();
      indexBuffer = CreateIndexBuffer< INDICES_PER_SPRITE >(capacity);
   }
}

void
CreateQuadVertexBuffer()
{
   auto& renderData = Data::renderData_.at(boundApplication_);
   auto& vertices = renderData.vertices;

   for (size_t layer = 0; layer < static_cast< size_t >(NUM_LAYERS); ++layer)
   {
      renderData.vertexBuffer.at(layer).Destroy();
      renderData.indexBuffer.at(layer).Destroy();
      if (vertices.at(layer).size() < MAX_NUM_VERTICES_PER_LAYER)
      {
         vertices.at(layer).resize(MAX_NUM_VERTICES_PER_LAYER);
      }
      EnsureLayerQuadBuffers(renderData, layer);
   }
}

void
CreateSyncObjects()
{
   if (!inFlightFences_.empty())
   {
      return;
   }
   imageAvailableSemaphores_.resize(MAX_FRAMES_IN_FLIGHT);
   inFlightFences_.resize(MAX_FRAMES_IN_FLIGHT);

   VkSemaphoreCreateInfo semaphoreInfo = {};
   semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

   VkFenceCreateInfo fenceInfo = {};
   fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
   fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

   for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++)
   {
      vk_check_error(vkCreateSemaphore(Data::vk_device, &semaphoreInfo, nullptr,
                                       &imageAvailableSemaphores_.at(i)),
                     fmt::format("Failed to create m_imageAvailableSemaphores[{}]!", i));
      vk_check_error(vkCreateFence(Data::vk_device, &fenceInfo, nullptr, &inFlightFences_.at(i)),
                     fmt::format("Failed to create m_inFlightFences[{}]!", i));
   }
}
} // namespace

void
WaitForFence(uint32_t frame)
{
   vkWaitForFences(Data::vk_device, 1, &inFlightFences_.at(frame), VK_TRUE, UINT64_MAX);
}

namespace {
void
CreatePipelineCache()
{
   VkPipelineCacheCreateInfo pipelineCacheCreateInfo = {};
   pipelineCacheCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
   vk_check_error(vkCreatePipelineCache(Data::vk_device, &pipelineCacheCreateInfo, nullptr,
                                        &Data::renderData_.at(boundApplication_).pipelineCache),
                  "");
}
} // namespace

[[nodiscard]] bool
IsInitialized()
{
   return initialized_ && Data::renderData_.contains(boundApplication_)
          && !Data::renderData_.at(boundApplication_).perInstance.empty();
}

[[nodiscard]] bool
IsAppActive(ApplicationType type)
{
   return initialized_ && Data::renderData_.contains(type)
          && !Data::renderData_.at(type).perInstance.empty();
}

void
SetAppMarker(ApplicationType type)
{
   boundApplication_ = type;
}

RenderData&
GetRenderData()
{
   return Data::renderData_.at(GetCurrentlyBoundType());
}

[[nodiscard]] ApplicationType
GetCurrentlyBoundType()
{
   return boundApplication_;
}

void
UpdateDescriptors()
{
   for (auto& [appType, renderData] : Data::renderData_)
   {
      renderData.descriptorDirty.fill(true);
   }
}

namespace {
void
CreateUniformBuffer()
{
   auto& renderData = Data::renderData_[boundApplication_];
   constexpr VkDeviceSize bufferSize = sizeof(UniformBufferObject);

   for (size_t frame = 0; frame < MAX_FRAMES_IN_FLIGHT; frame++)
   {
      auto& ubo = renderData.uniformBuffers.at(frame);
      if (ubo.buffer_ != VK_NULL_HANDLE)
      {
         ubo.Destroy();
      }

      ubo = Buffer::CreateBuffer(bufferSize, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                    | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
      ubo.Map();
   }
}

void
CreatePerInstanceBuffer()
{
   auto& renderData = Data::renderData_[boundApplication_];
   constexpr VkDeviceSize SSBObufferSize = MAX_NUM_SPRITES * sizeof(PerInstanceBuffer);

   for (size_t frame = 0; frame < MAX_FRAMES_IN_FLIGHT; frame++)
   {
      auto& sbo = renderData.ssbo.at(frame);
      if (sbo.buffer_ != VK_NULL_HANDLE)
      {
         sbo.Destroy();
      }

      sbo = Buffer::CreateBuffer(SSBObufferSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                    | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
      sbo.Map();

      // Seed active layer ranges so recreated SSBOs start synchronized with CPU state.
      auto* dest = static_cast< PerInstanceBuffer* >(sbo.mappedMemory_);
      for (size_t layer = 0; layer < NUM_LAYERS; ++layer)
      {
         const auto count = renderData.numMeshes.at(layer);
         if (count > 0U)
         {
            const size_t baseIdx = layer * MAX_SPRITES_PER_LAYER;
            memcpy(dest + baseIdx, renderData.perInstance.data() + baseIdx,
                   static_cast< size_t >(count) * sizeof(PerInstanceBuffer));
         }
      }
      renderData.dirtyInstances.at(frame).clear();
   }
}

void
UpdateUniformBuffer()
{
   auto& renderData = Data::renderData_.at(boundApplication_);
   const uint32_t frame = Data::currentFrame_;

   UniformBufferObject tmpUBO = {};
   tmpUBO.viewProj = renderData.projMat * renderData.viewMat;
   const auto lighting = SanitizeLighting(renderData.lighting);
   tmpUBO.lighting = {lighting.enabled ? 1.0f : 0.0f, lighting.ambient, lighting.intensity,
                      GetLightingCoverageScale(lighting)};
   const auto capture =
      GetLightingCapture(tmpUBO.viewProj, renderData.cascadeLayout, lighting);
   tmpUBO.viewport = {static_cast< float >(renderData.swapChainExtent.width),
                      static_cast< float >(renderData.swapChainExtent.height), capture.uvOffset.x,
                      capture.uvOffset.y};
   tmpUBO.postFx = renderData.postFx;
   const auto fogSettings = SanitizeFogOfWar(renderData.fogOfWar.settings);
   const bool fogActive = renderData.fogOfWar.active && fogSettings.enabled;
   tmpUBO.fogOfWar = {fogActive ? 1.0f : 0.0f, fogSettings.exploredBrightness,
                      fogSettings.exploredDesaturation, fogSettings.exploreMemory ? 1.0f : 0.0f};
   tmpUBO.fogWorldBounds = renderData.fogOfWar.worldBounds;

   auto& ubo = renderData.uniformBuffers.at(frame);
   if (!ubo.mapped_)
   {
      ubo.Map();
   }
   memcpy(ubo.mappedMemory_, &tmpUBO, sizeof(tmpUBO));
}
} // namespace

void
UpdatePerInstanceBuffer()
{
   auto& renderData = Data::renderData_.at(boundApplication_);
   const uint32_t frame = Data::currentFrame_;
   auto& dirty = renderData.dirtyInstances.at(frame);
   if (dirty.empty())
   {
      return;
   }

   auto& ssbo = renderData.ssbo.at(frame);
   if (ssbo.buffer_ == VK_NULL_HANDLE)
   {
      return;
   }
   if (!ssbo.mapped_)
   {
      ssbo.Map();
   }

   auto* dest = static_cast< PerInstanceBuffer* >(ssbo.mappedMemory_);
   for (const auto object : dirty)
   {
      dest[object] = renderData.perInstance.at(object);
   }

   dirty.clear();
}

namespace {
void
DestroyPipeline()
{
   vkDeviceWaitIdle(Data::vk_device);

   auto& renderData = Data::renderData_.at(boundApplication_);

   renderData.radianceCascades.Destroy();
   renderData.fogOfWarPass.Destroy();
   renderData.gpuProfiler.Destroy();

   for (size_t i = 0; i < renderData.swapChainImages.size(); ++i)
   {
      vkDestroySemaphore(Data::vk_device, renderData.renderFinishedSemaphores.at(i), nullptr);
      vkDestroyImageView(Data::vk_device, renderData.swapChainImageViews.at(i), nullptr);
   }

   vkDestroySwapchainKHR(Data::vk_device, renderData.swapChain, nullptr);
   renderData.swapChain = VK_NULL_HANDLE;
   vkDestroySurfaceKHR(Data::vk_instance, renderData.surface, nullptr);
   renderData.surface = VK_NULL_HANDLE;

   if (renderData.descriptorPool != VK_NULL_HANDLE)
   {
      vkDestroyDescriptorPool(Data::vk_device, renderData.descriptorPool, nullptr);
      renderData.descriptorPool = VK_NULL_HANDLE;
   }
   if (renderData.descriptorSetLayout != VK_NULL_HANDLE)
   {
      vkDestroyDescriptorSetLayout(Data::vk_device, renderData.descriptorSetLayout, nullptr);
      renderData.descriptorSetLayout = VK_NULL_HANDLE;
   }

   renderData.renderFinishedSemaphores.clear();
   renderData.swapChainImages.clear();
   renderData.swapChainImageViews.clear();
   renderData.descriptorSets.clear();
   renderData.swapChainImageFormat = VK_FORMAT_UNDEFINED;
   renderData.depthImageFormat = VK_FORMAT_UNDEFINED;

   if (renderData.colorImageView != VK_NULL_HANDLE)
   {
      vkDestroyImageView(Data::vk_device, renderData.colorImageView, nullptr);
      renderData.colorImageView = VK_NULL_HANDLE;
   }
   if (renderData.colorImage != VK_NULL_HANDLE)
   {
      vmaDestroyImage(Data::vk_hAllocator, renderData.colorImage, renderData.colorImageAllocation);
      renderData.colorImage = VK_NULL_HANDLE;
      renderData.colorImageAllocation = VK_NULL_HANDLE;
   }

   if (renderData.depthImageView != VK_NULL_HANDLE)
   {
      vkDestroyImageView(Data::vk_device, renderData.depthImageView, nullptr);
      renderData.depthImageView = VK_NULL_HANDLE;
   }
   if (renderData.depthImage != VK_NULL_HANDLE)
   {
      vmaDestroyImage(Data::vk_hAllocator, renderData.depthImage, renderData.depthImageAllocation);
      renderData.depthImage = VK_NULL_HANDLE;
      renderData.depthImageAllocation = VK_NULL_HANDLE;
   }

   vkDestroyPipeline(Data::vk_device, renderData.pipeline, nullptr);
   renderData.pipeline = VK_NULL_HANDLE;
   vkDestroyPipelineLayout(Data::vk_device, renderData.pipelineLayout, nullptr);
   renderData.pipelineLayout = VK_NULL_HANDLE;
   vkDestroyPipelineCache(Data::vk_device, renderData.pipelineCache, nullptr);
   renderData.pipelineCache = VK_NULL_HANDLE;
}
} // namespace

void
UpdateData()
{
   const auto& renderData = Data::renderData_.at(boundApplication_);
   if (renderData.descriptorDirty.at(Data::currentFrame_))
   {
      QuadShader::UpdateDescriptorSet(Data::currentFrame_);
   }

   UpdateUniformBuffer();
   UpdatePerInstanceBuffer();

   if (updateVertexBuffer_)
   {
      for (size_t layer = 0; layer < static_cast< size_t >(NUM_LAYERS); ++layer)
      {
         if (renderLayersChanged_.test(layer))
         {
            SetupVertexBuffer(static_cast< int32_t >(layer));
         }
      }

      updateVertexBuffer_ = false;
      renderLayersChanged_.reset();
   }
}

void
SetupVertexBuffer(const int32_t layer)
{
   const auto layerCasted = static_cast< size_t >(layer);
   auto& renderData = Data::renderData_.at(boundApplication_);
   EnsureLayerQuadBuffers(renderData, layerCasted);
}

void
MeshDeleted(const RenderInfo& renderInfo)
{
   MeshDeletedForApp(boundApplication_, renderInfo);
}

void
MeshDeletedForApp(ApplicationType type, const RenderInfo& renderInfo)
{
   if (!IsAppActive(type))
   {
      return;
   }

   auto& renderData = Data::renderData_.at(type);
   if (renderInfo.layer < 0 || std::cmp_greater_equal(renderInfo.layer, NUM_LAYERS)
       || renderInfo.layerIdx < 0
       || std::cmp_greater_equal(renderInfo.layerIdx, MAX_SPRITES_PER_LAYER) || renderInfo.idx < 0
       || std::cmp_greater_equal(renderInfo.idx, renderData.perInstance.size()))
   {
      return;
   }

   const auto layerIdx = static_cast< size_t >(renderInfo.layer);
   if (!renderData.verticesAvail.at(layerIdx).test(static_cast< size_t >(renderInfo.layerIdx)))
   {
      return;
   }

   renderData.perInstance.at(static_cast< size_t >(renderInfo.idx)) = {};
   renderData.verticesAvail.at(layerIdx).reset(static_cast< size_t >(renderInfo.layerIdx));
   renderData.deletedObjs_.at(layerIdx).push_back(static_cast< uint32_t >(renderInfo.layerIdx));
   renderData.directLights.erase(static_cast< uint32_t >(renderInfo.idx));

   if (renderData.vertices.at(layerIdx).size()
       >= (static_cast< size_t >(renderInfo.layerIdx) + 1U) * VERTICES_PER_SPRITE)
   {
      const auto offset = static_cast< size_t >(renderInfo.layerIdx) * VERTICES_PER_SPRITE;
      for (size_t vertexIdx = 0; vertexIdx < VERTICES_PER_SPRITE; ++vertexIdx)
      {
         renderData.vertices.at(layerIdx).at(offset + vertexIdx) = Vertex{};
      }
   }

   for (auto& dirty : renderData.dirtyInstances)
   {
      dirty.push_back(static_cast< uint32_t >(renderInfo.idx));
   }

   if (type == boundApplication_)
   {
      updateVertexBuffer_ = true;
      renderLayersChanged_.set(layerIdx);
   }
}

RenderInfo
MeshLoaded(const std::array< Vertex, VERTICES_PER_SPRITE >& vertices_in,
           const TextureIDs& textures_in, const glm::mat4& modelMat, const glm::vec4& color,
           const LightingMaterial& material, const SpriteSheetFrame& sheetFrame, float lightTime,
           bool blocksFov)
{
   auto* renderData = &Data::renderData_[boundApplication_];
   // convert from depth value to render layer
   const auto layer = LayerIndexFromDepth(vertices_in.front().position_.z);
   int32_t idx = 0;

   const auto layerIdxKey = static_cast< size_t >(layer);
   auto& vertices = renderData->vertices.at(layerIdxKey);
   auto& verticesAvail = renderData->verticesAvail.at(layerIdxKey);
   auto& deletedSlots = renderData->deletedObjs_.at(layerIdxKey);
   auto& numObjects = renderData->numMeshes.at(layerIdxKey);
   int32_t layerIdx = -1;

   while (!deletedSlots.empty())
   {
      const uint32_t candidate = deletedSlots.back();
      deletedSlots.pop_back();
      if (candidate < MAX_SPRITES_PER_LAYER && !verticesAvail.test(candidate))
      {
         layerIdx = static_cast< int32_t >(candidate);
         verticesAvail.set(candidate);
         break;
      }
   }

   if (layerIdx < 0 && numObjects < MAX_SPRITES_PER_LAYER && !verticesAvail.test(numObjects))
   {
      layerIdx = static_cast< int32_t >(numObjects);
      verticesAvail.set(numObjects);
   }

   if (layerIdx < 0)
   {
      for (uint32_t i = 0; i < MAX_SPRITES_PER_LAYER; ++i)
      {
         if (!verticesAvail.test(i))
         {
            layerIdx = static_cast< int32_t >(i);
            verticesAvail.set(i);
            break;
         }
      }
   }

   utils::Assert(layerIdx >= 0,
                 fmt::format("Renderer: Layer {} exceeded MAX_SPRITES_PER_LAYER ({})!", layer,
                             MAX_SPRITES_PER_LAYER));

   idx = layerIdx + (static_cast< int32_t >(MAX_SPRITES_PER_LAYER) * layer);
   for (uint32_t vertexIdx = 0; vertexIdx < VERTICES_PER_SPRITE; ++vertexIdx)
   {
      const auto offset = static_cast< uint32_t >(layerIdx) * VERTICES_PER_SPRITE;

      auto& vertex = vertices.at(offset + vertexIdx);
      vertex = vertices_in.at(vertexIdx);
      vertex.texCoordsDraw_.z = static_cast< float >(idx);
   }

   // Only increase the counter if we're not reusing the slot
   if (std::cmp_equal(numObjects, layerIdx))
   {
      numObjects++;
   }

   ++renderData->totalNumMeshes;

   SubmitMeshData(static_cast< uint32_t >(idx), textures_in, modelMat, color, material, sheetFrame,
                  lightTime, blocksFov);
   updateVertexBuffer_ = true;
   renderLayersChanged_.set(static_cast< size_t >(layer));

   return {.idx = idx, .layer = layer, .layerIdx = layerIdx};
}

void
SubmitMeshData(const uint32_t idx, const TextureIDs& ids, const glm::mat4& modelMat,
               const glm::vec4& color, const LightingMaterial& material,
               const SpriteSheetFrame& sheetFrame, float lightTime, bool blocksFov)
{
   auto& renderData = Data::renderData_[boundApplication_];
   auto& object = renderData.perInstance.at(idx);
   object.model = modelMat;
   object.color = color;
   const auto lighting = SanitizeLighting(material);
   const float intensityScale = EvaluateEmitterIntensity(lighting, lightTime);
   const float coneDirRad = glm::radians(EvaluateEmitterConeDirectionDeg(lighting, lightTime));
   const float coneHalfAngleRad = HasCone(lighting) ? glm::radians(lighting.coneAngle * 0.5f) : 0.0f;
   const bool usesDirect = UsesDirectLightPass(lighting);
   if (usesDirect)
   {
      // Encode direct-only emission via model[2][3] = -1 so radiance_scene.vert skips RC emission.
      PackConeParameters(object.model, coneDirRad, coneHalfAngleRad, lighting.coneSoftness);
      object.model = glm::row(object.model, 3,
                              glm::vec4(coneDirRad, coneHalfAngleRad, -1.0f,
                                        glm::row(object.model, 3).w));
      if (color.a > 0.001f && intensityScale > 0.001f)
      {
         const auto col0 = glm::vec2(glm::column(modelMat, 0));
         const auto col1 = glm::vec2(glm::column(modelMat, 1));
         const glm::vec2 basisX =
            glm::length(col0) > 1e-6f ? glm::normalize(col0) : glm::vec2(1.0f, 0.0f);
         const glm::vec2 basisY =
            glm::length(col1) > 1e-6f ? glm::normalize(col1) : glm::vec2(0.0f, 1.0f);
         const glm::vec2 rawWorldDir =
            (basisX * std::cos(coneDirRad)) + (basisY * std::sin(coneDirRad));
         const glm::vec2 worldDir =
            glm::length(rawWorldDir) > 1e-6f ? glm::normalize(rawWorldDir) : glm::vec2(1.0f, 0.0f);
         const float cosOuter = coneHalfAngleRad > 0.001f ? std::cos(coneHalfAngleRad) : -2.0f;
         const float cosInner =
            coneHalfAngleRad > 0.001f
               ? std::cos(coneHalfAngleRad * (1.0f - lighting.coneSoftness))
               : -2.0f;
         const auto worldPos = glm::vec2(glm::column(modelMat, 3));
         renderData.directLights[idx] = {
            .worldPos = worldPos,
            .worldRadius = lighting.lightRadius,
            .elevation = lighting.lightElevation,
            .color = lighting.emissionColor * (lighting.emissionStrength * intensityScale),
            .ignoreHostOccluder = lighting.ignoreHostOccluder,
            .worldConeDir = worldDir,
            .cosOuter = cosOuter,
            .cosInner = cosInner,
         };
      }
      else
      {
         renderData.directLights.erase(idx);
      }
   }
   else
   {
      PackConeParameters(object.model, coneDirRad, coneHalfAngleRad, lighting.coneSoftness);
      if (!renderData.directLights.empty())
      {
         renderData.directLights.erase(idx);
      }
   }
   object.emissionOpacity = {lighting.emissionColor * (lighting.emissionStrength * intensityScale),
                             lighting.receivesLight ? lighting.opacity : -lighting.opacity - 1.0f};
   if (lighting.hideSprite)
   {
      // Negative diffuse ID hides the sprite in default.vert and emits untextured light in RC.
      object.texSamples = {-1.0f, 0.0f, 0.0f, 0.0f};
   }
   else
   {
      object.texSamples.x = static_cast< float >(ids.at(0));
      // Shift optional mask/normal/height IDs by +1 so zero-initialized buffers mean "none".
      object.texSamples.y = ids.at(1) >= 0 ? static_cast< float >(ids.at(1) + 1) : 0.0f;
      object.texSamples.z = PackOptionalTextureIDs(ids.at(2), ids.at(3), blocksFov);
      object.texSamples.w = PackSpriteSheetFrame(sheetFrame);
   }

   for (auto& dirty : renderData.dirtyInstances)
   {
      dirty.push_back(idx);
   }
}

void
CreateLinePipeline()
{
   CreatePipeline< LineShader, LineVertex >("line.vert.spv", "line.frag.spv", PrimitiveType::LINE);
}

void
DrawLine(const glm::vec2& start, const glm::vec2& end)
{
   EditorData::lineVertices_.push_back(LineVertex{glm::vec3{start, 0.0f}});
   EditorData::lineVertices_.push_back(LineVertex{glm::vec3{end, 0.0f}});

   ++EditorData::numLines;
}

void
DrawDynamicLine(const glm::vec2& start, const glm::vec2& end)
{
   const auto totalNumVtx = EditorData::numGridLines * VERTICES_PER_LINE;
   if (EditorData::lineVertices_.size()
       < (totalNumVtx + EditorData::curDynLineIdx + VERTICES_PER_LINE))
   {
      EditorData::lineVertices_.push_back(LineVertex{glm::vec3{start, 0.0f}});
      EditorData::lineVertices_.push_back(LineVertex{glm::vec3{end, 0.0f}});
   }
   else
   {
      EditorData::lineVertices_.at(totalNumVtx + EditorData::curDynLineIdx++) =
         LineVertex{glm::vec3{start, 0.0f}};
      EditorData::lineVertices_.at(totalNumVtx + EditorData::curDynLineIdx++) =
         LineVertex{glm::vec3{end, 0.0f}};
   }
}

void
UpdateLineData(uint32_t startingLine)
{
   const auto lastLine = (EditorData::curDynLineIdx / VERTICES_PER_LINE) + EditorData::numGridLines;
   const auto numLines = lastLine - startingLine;

   if (numLines && EditorData::lineVertexBuffer.buffer_ != VK_NULL_HANDLE)
   {
      const auto bufferSize = numLines * sizeof(LineVertex) * VERTICES_PER_LINE;
      const auto offset = startingLine * sizeof(LineVertex) * VERTICES_PER_LINE;

      if (!EditorData::lineVertexBuffer.mapped_)
      {
         EditorData::lineVertexBuffer.Map();
      }
      auto* dest = static_cast< char* >(EditorData::lineVertexBuffer.mappedMemory_) + offset;
      memcpy(dest,
             EditorData::lineVertices_.data()
                + (static_cast< size_t >(startingLine) * VERTICES_PER_LINE),
             bufferSize);
   }
}

void
SetupLineData()
{
   EditorData::lineVertexBuffer = Buffer::CreateBuffer(
      sizeof(LineVertex) * MAX_NUM_LINES * 2,
      VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   EditorData::lineVertexBuffer.Map();

   EditorData::lineIndexBuffer = CreateIndexBuffer< INDICES_PER_LINE >(MAX_NUM_LINES);
}

void
CreateQuadBuffers()
{
   CreateQuadVertexBuffer();
   CreatePerInstanceBuffer();
}

void
NotifyFramebufferResized(int32_t width, int32_t height)
{
   if (const auto it = Data::renderData_.find(boundApplication_); it != Data::renderData_.end())
   {
      it->second.framebufferResized = true;
      if (width > 0 && height > 0)
      {
         it->second.windowSize_ = {width, height};
      }
   }
}

void
RecreateQuadPipeline()
{
   auto& renderData = Data::renderData_.at(boundApplication_);
   int32_t fbWidth = 0;
   int32_t fbHeight = 0;
   glfwGetFramebufferSize(renderData.windowHandle, &fbWidth, &fbHeight);
   if (fbWidth <= 0 || fbHeight <= 0)
   {
      renderData.framebufferResized = true;
      return;
   }

   vkDeviceWaitIdle(Data::vk_device);

   // Indirect render stuff
   // const auto commandsSize = m_renderCommands.size() * sizeof(VkDrawIndexedIndirectCommand);

   //////  Commands + draw count
   // const VkDeviceSize bufferSize = commandsSize + sizeof(uint32_t);

   // Buffer::CreateBuffer(bufferSize, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
   //                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
   //                      VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, m_indirectDrawsBuffer,
   //                      m_indirectDrawsBufferMemory);

   // void* data = nullptr;
   // vkMapMemory(Data::vk_device, m_indirectDrawsBufferMemory, 0, bufferSize, 0, &data);
   // memcpy(data, m_renderCommands.data(), static_cast< size_t >(bufferSize));
   // memcpy(static_cast< uint8_t* >(data) + commandsSize, &m_numMeshes, sizeof(uint32_t));


   DestroyPipeline();

   CreateRenderPipeline();
   CreateUniformBuffer();
   CreateQuadBuffers();

   QuadShader::CreateDescriptorPool();
   QuadShader::CreateDescriptorSets();
   QuadShader::UpdateDescriptorSets();
   renderData.framebufferResized = false;
}

void
FreeData(renderer::ApplicationType type, bool destroyPipeline)
{
   vkDeviceWaitIdle(Data::vk_device);

   if (Data::renderData_.contains(type))
   {
      auto& renderData = Data::renderData_.at(type);

      for (size_t layer = 0; layer < static_cast< size_t >(NUM_LAYERS); ++layer)
      {
         renderData.indexBuffer.at(layer).Destroy();

         renderData.vertexBuffer.at(layer).Destroy();
         renderData.vertices.at(layer).clear();

         renderData.verticesAvail.at(layer).reset();
         renderData.deletedObjs_.at(layer).clear();
         renderData.numMeshes.at(layer) = 0;

         if (!destroyPipeline)
         {
            renderData.vertices.at(layer).resize(MAX_NUM_VERTICES_PER_LAYER);
         }
      }
      renderData.totalNumMeshes = 0;
      renderData.directLights.clear();

      for (size_t i = 0; i < renderData.uniformBuffers.size(); ++i)
      {
         if (destroyPipeline)
         {
            renderData.uniformBuffers.at(i).Destroy();
         }
         renderData.ssbo.at(i).Destroy();
         renderData.dirtyInstances.at(i).clear();
      }
      renderData.descriptorDirty.fill(false);

      if (type == ApplicationType::EDITOR)
      {
         // Lines
         EditorData::lineVertexBuffer.Destroy();
         EditorData::lineIndexBuffer.Destroy();
         EditorData::lineVertices_.clear();

         if (EditorData::linePipeline_ != VK_NULL_HANDLE)
         {
            vkDestroyPipeline(Data::vk_device, EditorData::linePipeline_, nullptr);
            EditorData::linePipeline_ = VK_NULL_HANDLE;
         }
         if (EditorData::linePipelineLayout_ != VK_NULL_HANDLE)
         {
            vkDestroyPipelineLayout(Data::vk_device, EditorData::linePipelineLayout_, nullptr);
            EditorData::linePipelineLayout_ = VK_NULL_HANDLE;
         }

         EditorData::numGridLines = 0;
         EditorData::numLines = 0;
         EditorData::curDynLineIdx = 0;
      }

      if (destroyPipeline)
      {
         renderData.perInstance.clear();

         const auto prevBound = boundApplication_;
         boundApplication_ = type;
         DestroyPipeline();
         boundApplication_ = prevBound;
         Data::renderData_.erase(type);
      }
   }
}

void
Shutdown()
{
   if (!initialized_)
   {
      return;
   }

   if (Data::vk_device != VK_NULL_HANDLE)
   {
      vkDeviceWaitIdle(Data::vk_device);
   }

   std::vector< ApplicationType > appTypes;
   appTypes.reserve(Data::renderData_.size());
   for (const auto& [type, _] : Data::renderData_)
   {
      appTypes.push_back(type);
   }
   for (const auto type : appTypes)
   {
      FreeData(type, true);
   }

   TextureLibrary::Clear();

   if (Data::vk_device != VK_NULL_HANDLE)
   {
      for (auto* fence : inFlightFences_)
      {
         vkDestroyFence(Data::vk_device, fence, nullptr);
      }
      inFlightFences_.clear();

      for (auto* semaphore : imageAvailableSemaphores_)
      {
         vkDestroySemaphore(Data::vk_device, semaphore, nullptr);
      }
      imageAvailableSemaphores_.clear();

      if (Data::commandPool != VK_NULL_HANDLE)
      {
         vkDestroyCommandPool(Data::vk_device, Data::commandPool, nullptr);
         Data::commandPool = VK_NULL_HANDLE;
      }
      Data::commandBuffers.clear();

      if (Data::vk_hAllocator != VK_NULL_HANDLE)
      {
         vmaDestroyAllocator(Data::vk_hAllocator);
         Data::vk_hAllocator = VK_NULL_HANDLE;
      }

      vkDestroyDevice(Data::vk_device, nullptr);
      Data::vk_device = VK_NULL_HANDLE;
   }

   DestroyDebugUtilsMessenger(Data::vk_instance, debugMessenger_);
   debugMessenger_ = VK_NULL_HANDLE;

   if (Data::vk_instance != VK_NULL_HANDLE)
   {
      vkDestroyInstance(Data::vk_instance, nullptr);
      Data::vk_instance = VK_NULL_HANDLE;
   }

   Data::vk_physicalDevice = VK_NULL_HANDLE;
   Data::vk_graphicsQueue = VK_NULL_HANDLE;
   presentQueue_ = VK_NULL_HANDLE;
   Data::currentFrame_ = 0;
   initialized_ = false;
}


void
Initialize(GLFWwindow* windowHandle, ApplicationType type)
{
   SetAppMarker(type);
   auto& renderData = Data::renderData_[boundApplication_];
   renderData.windowHandle = windowHandle;

   int32_t width = {};
   int32_t height = {};
   glfwGetFramebufferSize(windowHandle, &width, &height);

   renderData.windowSize_ = glm::ivec2(width, height);

   if (not initialized_)
   {
      CreateInstance();
   }

   vk_check_error(glfwCreateWindowSurface(Data::vk_instance, renderData.windowHandle, nullptr,
                                          &renderData.surface),
                  "failed to create window surface!");

   if (not initialized_)
   {
      CreateDevice();
      VmaAllocatorCreateInfo allocatorInfo = {};
      allocatorInfo.physicalDevice = Data::vk_physicalDevice;
      allocatorInfo.device = Data::vk_device;
      allocatorInfo.instance = Data::vk_instance;
      allocatorInfo.vulkanApiVersion = Data::vulkanApiVersion_;


      vmaCreateAllocator(&allocatorInfo, &Data::vk_hAllocator);
   }

   for (uint32_t layer = 0; layer < NUM_LAYERS; ++layer)
   {
      renderData.vertices.at(layer).resize(MAX_NUM_VERTICES_PER_LAYER);
   }

   renderData.perInstance.resize(MAX_NUM_SPRITES);

   CreateRenderPipeline();
   CreateUniformBuffer();

   initialized_ = true;
}

void
CreateRenderPipeline()
{
   auto& renderData = Data::renderData_[boundApplication_];

   if (renderData.surface == VK_NULL_HANDLE)
   {
      vk_check_error(glfwCreateWindowSurface(Data::vk_instance, renderData.windowHandle, nullptr,
                                             &renderData.surface),
                     "failed to create window surface!");
   }

   CreateSwapchain();
   CreateImageViews();
   CreateCommandPool();
   CreatePipelineCache();
   CreateColorResources();
   CreateDepthResources();
   QuadShader::CreateDescriptorSetLayout();
   renderData.radianceCascades.Create(renderData);
   renderData.fogOfWarPass.Create(renderData);
   const auto queueFamilies = FindQueueFamilies(Data::vk_physicalDevice, renderData.surface);
   renderData.gpuProfiler.Create(Data::vk_physicalDevice, Data::vk_device,
                                 queueFamilies.graphicsFamily);
   CreatePipeline< QuadShader, Vertex >("vert.spv", "frag.spv", PrimitiveType::TRIANGLE);
   CreateSyncObjects();
}

void
Render(Application* app)
{
   LOOPER_PROFILE_SCOPE_CAT("Renderer::Render", ProfileCategory::Render);
   auto& renderData = Data::renderData_.at(boundApplication_);

   int32_t fbWidth = 0;
   int32_t fbHeight = 0;
   glfwGetFramebufferSize(renderData.windowHandle, &fbWidth, &fbHeight);
   if (fbWidth <= 0 || fbHeight <= 0)
   {
      renderData.framebufferResized = true;
      return;
   }

   if (renderData.framebufferResized
       || std::cmp_not_equal(fbWidth, renderData.swapChainExtent.width)
       || std::cmp_not_equal(fbHeight, renderData.swapChainExtent.height))
   {
      RecreateQuadPipeline();
      if (renderData.framebufferResized)
      {
         return;
      }
   }

   // Wait once for only the current frame slot so the other in-flight frame can keep running on GPU.
   {
      LOOPER_PROFILE_SCOPE_CAT("Sync: Wait Fence", ProfileCategory::Sync);
      vkWaitForFences(Data::vk_device, 1, &inFlightFences_.at(Data::currentFrame_), VK_TRUE,
                      UINT64_MAX);
   }

   renderData.gpuProfiler.ResolveFrame(Data::currentFrame_);

   // Submit current transforms/materials before the lighting and main scene passes.
   {
      LOOPER_PROFILE_SCOPE_CAT("Prepare Render", ProfileCategory::Render);
      app->PrepareRender();
   }
   {
      LOOPER_PROFILE_SCOPE_CAT("Upload UBO/SSBO", ProfileCategory::Render);
      UpdateData();
   }

   uint32_t imageIndex = {};
   VkResult acquireResult = VK_SUCCESS;
   {
      LOOPER_PROFILE_SCOPE_CAT("Sync: Acquire Image", ProfileCategory::Sync);
      acquireResult = vkAcquireNextImageKHR(
         Data::vk_device, renderData.swapChain, UINT64_MAX,
         imageAvailableSemaphores_.at(Data::currentFrame_), VK_NULL_HANDLE, &imageIndex);
   }
   if (acquireResult == VK_ERROR_OUT_OF_DATE_KHR)
   {
      RecreateQuadPipeline();
      return;
   }
   if (acquireResult != VK_SUBOPTIMAL_KHR)
   {
      vk_check_error(acquireResult, "Failed to acquire swapchain image!");
   }

   {
      LOOPER_PROFILE_SCOPE_CAT("Record CmdBuffer", ProfileCategory::Render);
      CreateCommandBuffers(app, imageIndex);
   }

   VkSemaphoreSubmitInfo waitSemaphoreInfo = {};
   waitSemaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
   waitSemaphoreInfo.semaphore = imageAvailableSemaphores_.at(Data::currentFrame_);
   waitSemaphoreInfo.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

   VkCommandBufferSubmitInfo cmdBufferInfo = {};
   cmdBufferInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
   cmdBufferInfo.commandBuffer = Data::commandBuffers.at(Data::currentFrame_);

   VkSemaphoreSubmitInfo signalSemaphoreInfo = {};
   signalSemaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
   signalSemaphoreInfo.semaphore = renderData.renderFinishedSemaphores.at(imageIndex);
   signalSemaphoreInfo.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

   VkSubmitInfo2 submitInfo = {};
   submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
   submitInfo.waitSemaphoreInfoCount = 1;
   submitInfo.pWaitSemaphoreInfos = &waitSemaphoreInfo;
   submitInfo.commandBufferInfoCount = 1;
   submitInfo.pCommandBufferInfos = &cmdBufferInfo;
   submitInfo.signalSemaphoreInfoCount = 1;
   submitInfo.pSignalSemaphoreInfos = &signalSemaphoreInfo;

   vkResetFences(Data::vk_device, 1, &inFlightFences_.at(Data::currentFrame_));

   {
      LOOPER_PROFILE_SCOPE_CAT("Queue Submit", ProfileCategory::Render);
      vk_check_error(vkQueueSubmit2(Data::vk_graphicsQueue, 1, &submitInfo,
                                    inFlightFences_.at(Data::currentFrame_)),
                     "failed to submit draw command buffer!");
   }

   VkPresentInfoKHR presentInfo = {};
   presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;

   presentInfo.waitSemaphoreCount = 1;
   presentInfo.pWaitSemaphores = &renderData.renderFinishedSemaphores.at(imageIndex);

   presentInfo.swapchainCount = 1;
   presentInfo.pSwapchains = &renderData.swapChain;

   presentInfo.pImageIndices = &imageIndex;

   VkResult presentResult = VK_SUCCESS;
   {
      LOOPER_PROFILE_SCOPE_CAT("Sync: Present", ProfileCategory::Sync);
      presentResult = vkQueuePresentKHR(presentQueue_, &presentInfo);
   }

   if (presentResult == VK_ERROR_OUT_OF_DATE_KHR || presentResult == VK_SUBOPTIMAL_KHR
       || acquireResult == VK_SUBOPTIMAL_KHR)
   {
      RecreateQuadPipeline();
   }
   else
   {
      vk_check_error(presentResult, "Failed to present swapchain image!");
   }

   Data::currentFrame_ = GetNextFrame();
}

} // namespace looper::renderer
