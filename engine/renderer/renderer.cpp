
#include "renderer.hpp"
#include "application.hpp"
#include "buffer.hpp"
#include "command.hpp"
#include "helpers.hpp"
#include "logger/logger.hpp"
#include "shader.hpp"
#include "texture.hpp"
#include "utils/assert.hpp"
#include "utils/file_manager.hpp"
#include "utils/profiler.hpp"
#include "vulkan_common.hpp"


#include <vk_mem_alloc.h>

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtx/transform.hpp>

#include <array>
#include <optional>
#include <string_view>
#include <utility>

namespace looper::renderer {

namespace {
bool initialized_ = false;

bool updateVertexBuffer_ = false;
std::vector< int32_t > renderLayersChanged_ = {};

VkDebugUtilsMessengerCreateInfoEXT debugCreateInfo_ = {};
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

   auto& descriptorSetLayout = type == PrimitiveType::LINE ? EditorData::lineDescriptorSetLayout_
                                                           : renderData.descriptorSetLayout;

   auto [vertexInfo, fragmentInfo] =
      VulkanShader::CreateShader(Data::vk_device, vertexShader, fragmentShader);
   auto shaderStages = std::to_array({vertexInfo.shaderInfo, fragmentInfo.shaderInfo});

   auto const bindingDescription = VertexType::getBindingDescription();
   auto attributeDescriptions = VertexType::getAttributeDescriptions();

   VkPipelineVertexInputStateCreateInfo vertexInputInfo = {};
   vertexInputInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
   vertexInputInfo.vertexBindingDescriptionCount = 1;
   vertexInputInfo.vertexAttributeDescriptionCount =
      static_cast< uint32_t >(attributeDescriptions.size());
   vertexInputInfo.pVertexBindingDescriptions = &bindingDescription;
   vertexInputInfo.pVertexAttributeDescriptions = attributeDescriptions.data();

   VkPipelineInputAssemblyStateCreateInfo inputAssembly = {};
   inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
   inputAssembly.topology = ShaderType::TOPOLOGY;
   inputAssembly.primitiveRestartEnable = VK_FALSE;

   VkViewport viewport = {};
   viewport.x = 0.0f;
   viewport.y = 0.0f;
   viewport.width = static_cast< float >(renderData.swapChainExtent.width);
   viewport.height = static_cast< float >(renderData.swapChainExtent.height);
   viewport.minDepth = 0.0f;
   viewport.maxDepth = 1.0f;

   VkRect2D scissor = {};
   scissor.offset = {.x = 0, .y = 0};
   scissor.extent = renderData.swapChainExtent;

   VkPipelineViewportStateCreateInfo viewportState = {};
   viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
   viewportState.viewportCount = 1;
   viewportState.pViewports = &viewport;
   viewportState.scissorCount = 1;
   viewportState.pScissors = &scissor;

   VkPipelineRasterizationStateCreateInfo rasterizer = {};
   rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
   rasterizer.depthClampEnable = VK_FALSE;
   rasterizer.rasterizerDiscardEnable = VK_FALSE;
   rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
   rasterizer.lineWidth = 1.0f;
   rasterizer.cullMode = VK_CULL_MODE_BACK_BIT;
   // rasterizer.frontFace = VK_FRONT_FACE_CLOCKWISE;
   rasterizer.frontFace = VK_FRONT_FACE_CLOCKWISE;
   rasterizer.depthBiasEnable = VK_FALSE;

   VkPipelineMultisampleStateCreateInfo const multisampling = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .pNext = {},
      .flags = {},
      .rasterizationSamples = renderer::Data::msaaSamples,
      .sampleShadingEnable = VK_FALSE,
      .minSampleShading = {},
      .pSampleMask = {},
      .alphaToCoverageEnable = {},
      .alphaToOneEnable = {},
   };

   // Define depth and stencil state
   VkStencilOpState stencilOp{};
   stencilOp.failOp = VK_STENCIL_OP_KEEP;
   stencilOp.passOp = VK_STENCIL_OP_KEEP;
   stencilOp.depthFailOp = VK_STENCIL_OP_KEEP;
   stencilOp.compareOp = VK_COMPARE_OP_ALWAYS;
   stencilOp.compareMask = 0xFF;
   stencilOp.writeMask = 0xFF;
   stencilOp.reference = 0x01;

   VkPipelineDepthStencilStateCreateInfo depthStencil = {};
   depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
   depthStencil.depthTestEnable = VK_TRUE;
   depthStencil.depthWriteEnable = VK_TRUE;
   depthStencil.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
   depthStencil.depthBoundsTestEnable = VK_FALSE;
   depthStencil.minDepthBounds = 0.0f;
   depthStencil.maxDepthBounds = 1.0f;
   depthStencil.stencilTestEnable = VK_TRUE;
   depthStencil.front = stencilOp;
   depthStencil.back = stencilOp;

   VkPipelineColorBlendAttachmentState colorBlendAttachment = {};
   colorBlendAttachment.colorWriteMask = VkColorComponentFlags{VK_COLOR_COMPONENT_R_BIT}
                                         | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT
                                         | VK_COLOR_COMPONENT_A_BIT;
   colorBlendAttachment.blendEnable = VK_TRUE;
   colorBlendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
   colorBlendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
   colorBlendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
   colorBlendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
   colorBlendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
   colorBlendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;

   VkPipelineColorBlendStateCreateInfo colorBlending = {};
   colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
   colorBlending.logicOpEnable = VK_FALSE;
   colorBlending.logicOp = VK_LOGIC_OP_COPY;
   colorBlending.attachmentCount = 1;
   colorBlending.pAttachments = &colorBlendAttachment;
   colorBlending.blendConstants[0] = 0.0f;
   colorBlending.blendConstants[1] = 0.0f;
   colorBlending.blendConstants[2] = 0.0f;
   colorBlending.blendConstants[3] = 0.0f;

   VkPipelineLayoutCreateInfo pipelineLayoutInfo = {};
   pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   pipelineLayoutInfo.setLayoutCount = 1;
   pipelineLayoutInfo.pSetLayouts = &descriptorSetLayout;

   // Define push constant range
   VkPushConstantRange pushConstantRange{};
   pushConstantRange.stageFlags = ShaderType::SHADER_STAGE_FLAGS;
   pushConstantRange.offset = 0;
   pushConstantRange.size = sizeof(typename ShaderType::PushConstants);

   if constexpr (ShaderType::HAS_PUSHCONSTANTS)
   {
      pipelineLayoutInfo.pushConstantRangeCount = 1;
      pipelineLayoutInfo.pPushConstantRanges = &pushConstantRange;
   }

   vk_check_error(
      vkCreatePipelineLayout(Data::vk_device, &pipelineLayoutInfo, nullptr, &pipeLineLayout),
      "failed to create pipeline layout!");

   std::vector< VkDynamicState > dynamicStateEnables = {VK_DYNAMIC_STATE_LINE_WIDTH};

   VkPipelineDynamicStateCreateInfo pipelineDynamicStateCreateInfo{};
   pipelineDynamicStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
   pipelineDynamicStateCreateInfo.pDynamicStates = dynamicStateEnables.data();
   pipelineDynamicStateCreateInfo.dynamicStateCount =
      static_cast< uint32_t >(dynamicStateEnables.size());
   pipelineDynamicStateCreateInfo.flags = 0;

   VkGraphicsPipelineCreateInfo pipelineInfo{};
   pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
   pipelineInfo.stageCount = 2;
   pipelineInfo.pStages = shaderStages.data();
   pipelineInfo.pDynamicState = &pipelineDynamicStateCreateInfo;
   pipelineInfo.pVertexInputState = &vertexInputInfo;
   pipelineInfo.pInputAssemblyState = &inputAssembly;
   pipelineInfo.pViewportState = &viewportState;
   pipelineInfo.pRasterizationState = &rasterizer;
   pipelineInfo.pMultisampleState = &multisampling;
   pipelineInfo.pDepthStencilState = &depthStencil;
   pipelineInfo.pColorBlendState = &colorBlending;
   pipelineInfo.layout = pipeLineLayout;
   pipelineInfo.renderPass = renderData.renderPass;
   pipelineInfo.subpass = 0;
   pipelineInfo.basePipelineHandle = VK_NULL_HANDLE;


   vk_check_error(vkCreateGraphicsPipelines(Data::vk_device, VK_NULL_HANDLE, 1, &pipelineInfo,
                                            nullptr, &pipeline),
                  "failed to create graphics pipeline!");

   // Shader info can be destroyed after the pipeline is created
   vertexInfo.Destroy();
   fragmentInfo.Destroy();
}

template < auto INDICES_PER_OBJECT >
Buffer
CreateIndexBuffer(std::vector< IndexType >& indices, const size_t numObjects)
{
   if (!numObjects)
   {
      return {};
   }

   indices.resize(numObjects * static_cast< size_t >(INDICES_PER_OBJECT));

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

   auto stagingBuffer = Buffer::CreateBuffer(bufferSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                                | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

   void* data = nullptr;
   vmaMapMemory(Data::vk_hAllocator, stagingBuffer.allocation_, &data);
   memcpy(data, indices.data(), bufferSize);
   vmaUnmapMemory(Data::vk_hAllocator, stagingBuffer.allocation_);

   auto indexBuffer = Buffer::CreateBuffer(
      bufferSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

   Buffer::CopyBuffer(stagingBuffer.buffer_, indexBuffer.buffer_, bufferSize);

   stagingBuffer.Destroy();

   return indexBuffer;
}


void
CreateInstance()
{
   const bool enableValidation = ENABLE_VALIDATION && CheckValidationLayerSupport();
   if (ENABLE_VALIDATION && !enableValidation)
   {
      Logger::Warn("VK_LAYER_KHRONOS_validation unavailable. Continuing without Vulkan validation.");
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

   if (enableValidation)
   {
      createInfo.enabledLayerCount = static_cast< uint32_t >(VALIDATION_LAYERS.size());
      createInfo.ppEnabledLayerNames = VALIDATION_LAYERS.data();

      PopulateDebugMessengerCreateInfo(debugCreateInfo_);
      createInfo.pNext = static_cast< void* >(&debugCreateInfo_);
   }

   vk_check_error(vkCreateInstance(&createInfo, nullptr, &Data::vk_instance),
                  "instance not created properly!");

   Data::vulkanApiVersion_ = instanceApiVersion;
   if (enableValidation)
   {
      debugMessenger_ = CreateDebugUtilsMessenger(Data::vk_instance, debugCreateInfo_);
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

   VkPhysicalDeviceFeatures deviceFeatures = {};
   deviceFeatures.samplerAnisotropy = VK_TRUE;
   deviceFeatures.wideLines = VK_TRUE;

   VkDeviceCreateInfo createInfo = {};
   createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
   createInfo.pNext = &deviceFeatures_11;

   createInfo.queueCreateInfoCount = static_cast< uint32_t >(queueCreateInfos.size());
   createInfo.pQueueCreateInfos = queueCreateInfos.data();

   createInfo.pEnabledFeatures = &deviceFeatures;

   createInfo.enabledExtensionCount = static_cast< uint32_t >(DEVICE_EXTENSIONS.size());
   createInfo.ppEnabledExtensionNames = DEVICE_EXTENSIONS.data();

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
}

void
CreateColorResources()
{
   auto& renderData = Data::renderData_.at(boundApplication_);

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
CreateRenderPass()
{
   auto& renderData = Data::renderData_.at(boundApplication_);

   VkAttachmentDescription colorAttachment = {
      .flags = {},
      .format = renderData.swapChainImageFormat,
      .samples = renderer::Data::msaaSamples,
      .loadOp = {},
      .storeOp = {},
      .stencilLoadOp = {},
      .stencilStoreOp = {},
      .initialLayout = {},
      .finalLayout = {},
   };
   // colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
   colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
   colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
   colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
   colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
   colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   colorAttachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

   VkAttachmentDescription depthStencilAttachment = {
      .flags = {},
      .format = FindDepthFormat(),
      .samples = renderer::Data::msaaSamples,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
      .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .stencilStoreOp = {},
      .initialLayout = {},
      .finalLayout = {},
   }; // Load stencil buffer
   depthStencilAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE; // Store stencil buffer
   depthStencilAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   depthStencilAttachment.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

   VkAttachmentDescription const colorAttachmentResolve = {
      .flags = {},
      .format = renderData.swapChainImageFormat,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
      .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
      .finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
   };

   VkAttachmentReference colorAttachmentRef = {};
   colorAttachmentRef.attachment = 0;
   colorAttachmentRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

   VkAttachmentReference depthStencilAttachmentRef = {};
   depthStencilAttachmentRef.attachment = 1;
   depthStencilAttachmentRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

   VkAttachmentReference colorAttachmentResolveRef = {};
   colorAttachmentResolveRef.attachment = 2;
   colorAttachmentResolveRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

   VkSubpassDescription subpass = {};
   subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
   subpass.colorAttachmentCount = 1;
   subpass.pColorAttachments = &colorAttachmentRef;
   subpass.pDepthStencilAttachment = &depthStencilAttachmentRef;
   subpass.pResolveAttachments = &colorAttachmentResolveRef;

   VkSubpassDependency dependency = {};
   dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
   dependency.dstSubpass = 0;
   dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
   dependency.srcAccessMask = 0;
   dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
   dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

   std::array< VkAttachmentDescription, 3 > attachments = {
      colorAttachment,
      depthStencilAttachment,
      colorAttachmentResolve,
   };
   VkRenderPassCreateInfo renderPassInfo = {};
   renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
   renderPassInfo.attachmentCount = static_cast< uint32_t >(attachments.size());
   renderPassInfo.pAttachments = attachments.data();
   renderPassInfo.subpassCount = 1;
   renderPassInfo.pSubpasses = &subpass;
   renderPassInfo.dependencyCount = 1;
   renderPassInfo.pDependencies = &dependency;

   vk_check_error(
      vkCreateRenderPass(Data::vk_device, &renderPassInfo, nullptr, &renderData.renderPass),
      "failed to create render pass!");
}

void
CreateFramebuffers()
{
   auto& renderData = Data::renderData_.at(boundApplication_);

   renderData.swapChainFramebuffers.resize(renderData.swapChainImageViews.size());

   for (size_t i = 0; i < renderData.swapChainImageViews.size(); i++)
   {
      std::array< VkImageView, 3 > attachments = {
         renderData.colorImageView,
         renderData.depthImageView,
         renderData.swapChainImageViews.at(i),
      };

      VkFramebufferCreateInfo framebufferInfo = {};
      framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
      framebufferInfo.renderPass = renderData.renderPass;
      framebufferInfo.attachmentCount = static_cast< uint32_t >(attachments.size());
      framebufferInfo.pAttachments = attachments.data();
      framebufferInfo.width = renderData.swapChainExtent.width;
      framebufferInfo.height = renderData.swapChainExtent.height;
      framebufferInfo.layers = 1;

      vk_check_error(vkCreateFramebuffer(Data::vk_device, &framebufferInfo, nullptr,
                                         &renderData.swapChainFramebuffers.at(i)),
                     "Failed to create framebuffer!");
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

   std::array< VkClearValue, 2 > clearValues{};
   clearValues.at(0).color = {{0.3f, 0.5f, 0.1f, 1.0f}};
   clearValues.at(1).depthStencil = {.depth = 1.0f, .stencil = 0};

   VkRenderPassBeginInfo renderPassInfo{};
   renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
   renderPassInfo.renderPass = renderData.renderPass;
   renderPassInfo.renderArea.offset = {.x = 0, .y = 0};
   renderPassInfo.renderArea.extent = renderData.swapChainExtent;
   renderPassInfo.clearValueCount = static_cast< uint32_t >(clearValues.size());
   renderPassInfo.pClearValues = clearValues.data();

   renderPassInfo.framebuffer = renderData.swapChainFramebuffers.at(imageIndex);

   auto* cmdBuffer = Data::commandBuffers.at(Data::currentFrame_);
   vk_check_error(vkResetCommandBuffer(cmdBuffer, 0), "Failed to reset frame command buffer");
   vk_check_error(vkBeginCommandBuffer(cmdBuffer, &beginInfo), "");

   renderData.gpuProfiler.BeginFrame(cmdBuffer, Data::currentFrame_);
   {
      const GpuProfiler::ScopedPass frameGpuPass(&renderData.gpuProfiler, cmdBuffer,
                                                 Data::currentFrame_, "GPU Frame Total");

      renderData.radianceCascades.Record(cmdBuffer, renderData, Data::currentFrame_,
                                         &renderData.gpuProfiler);

      {
         const GpuProfiler::ScopedPass mainRenderPass(&renderData.gpuProfiler, cmdBuffer,
                                                      Data::currentFrame_, "Main Render Pass");
         vkCmdSetLineWidth(cmdBuffer, 2.0f);
         vkCmdBeginRenderPass(cmdBuffer, &renderPassInfo, VK_SUBPASS_CONTENTS_INLINE);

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

         vkCmdEndRenderPass(cmdBuffer);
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

   auto stagingBuffer = Buffer::CreateBuffer(copyBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                                | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

   void* data = nullptr;
   vmaMapMemory(Data::vk_hAllocator, stagingBuffer.allocation_, &data);
   memcpy(data, srcData, static_cast< size_t >(copyBytes));
   vmaUnmapMemory(Data::vk_hAllocator, stagingBuffer.allocation_);

   Buffer::CopyBuffer(stagingBuffer.buffer_, dstBuffer.buffer_, copyBytes);
   stagingBuffer.Destroy();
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
      indexBuffer = CreateIndexBuffer< INDICES_PER_SPRITE >(renderData.indices.at(layer), capacity);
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
   tmpUBO.view = renderData.viewMat;
   tmpUBO.proj = renderData.projMat;
   const auto lighting = SanitizeLighting(renderData.lighting);
   tmpUBO.lighting = {lighting.enabled ? 1.0f : 0.0f, lighting.ambient, lighting.intensity,
                      GetLightingCoverageScale(lighting)};
   const auto layout =
      GetCascadeLayout(renderData.swapChainExtent.width, renderData.swapChainExtent.height);
   const auto capture = GetLightingCapture(tmpUBO.proj * tmpUBO.view, layout, lighting);
   tmpUBO.viewport = {static_cast< float >(renderData.swapChainExtent.width),
                      static_cast< float >(renderData.swapChainExtent.height), capture.uvOffset.x,
                      capture.uvOffset.y};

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
   renderData.gpuProfiler.Destroy();

   for (size_t i = 0; i < renderData.swapChainImages.size(); ++i)
   {
      vkDestroySemaphore(Data::vk_device, renderData.renderFinishedSemaphores.at(i), nullptr);
      vkDestroyFramebuffer(Data::vk_device, renderData.swapChainFramebuffers.at(i), nullptr);
      vkDestroyImageView(Data::vk_device, renderData.swapChainImageViews.at(i), nullptr);
   }

   vkDestroySwapchainKHR(Data::vk_device, renderData.swapChain, nullptr);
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
   renderData.swapChainFramebuffers.clear();
   renderData.descriptorSets.clear();
   renderData.swapChainImageFormat = VK_FORMAT_UNDEFINED;

   vkDestroyImageView(Data::vk_device, renderData.colorImageView, nullptr);
   vmaDestroyImage(Data::vk_hAllocator, renderData.colorImage, renderData.colorImageAllocation);

   vkDestroyImageView(Data::vk_device, renderData.depthImageView, nullptr);
   vmaDestroyImage(Data::vk_hAllocator, renderData.depthImage, renderData.depthImageAllocation);

   vkDestroyPipeline(Data::vk_device, renderData.pipeline, nullptr);
   vkDestroyPipelineLayout(Data::vk_device, renderData.pipelineLayout, nullptr);
   vkDestroyPipelineCache(Data::vk_device, renderData.pipelineCache, nullptr);
   vkDestroyRenderPass(Data::vk_device, renderData.renderPass, nullptr);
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
      const std::set< int32_t > layers(renderLayersChanged_.begin(), renderLayersChanged_.end());
      for (const auto layer : layers)
      {
         SetupVertexBuffer(layer);
      }

      updateVertexBuffer_ = false;
      renderLayersChanged_.clear();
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
   auto* renderData = &Data::renderData_[boundApplication_];

   const auto layerIdx = static_cast< size_t >(renderInfo.layer);
   renderData->verticesAvail.at(layerIdx).reset(static_cast< size_t >(renderInfo.layerIdx));
   renderData->deletedObjs_.at(layerIdx).push_back(static_cast< uint32_t >(renderInfo.layerIdx));


   for (uint32_t vertexIdx = 0; vertexIdx < VERTICES_PER_SPRITE; ++vertexIdx)
   {
      const auto offset = static_cast< uint32_t >(renderInfo.layerIdx) * VERTICES_PER_SPRITE;

      auto& vertex =
         renderData->vertices.at(static_cast< uint32_t >(renderInfo.layer)).at(offset + vertexIdx);
      vertex = Vertex{};
   }

   for (auto& dirty : renderData->dirtyInstances)
   {
      dirty.push_back(static_cast< uint32_t >(renderInfo.idx));
   }

   updateVertexBuffer_ = true;
   renderLayersChanged_.push_back(renderInfo.layer);
}

RenderInfo
MeshLoaded(const std::vector< Vertex >& vertices_in, const TextureIDs& textures_in,
           const glm::mat4& modelMat, const glm::vec4& color, const LightingMaterial& material,
           const SpriteSheetFrame& sheetFrame)
{
   auto* renderData = &Data::renderData_[boundApplication_];
   // convert from depth value to render layer
   const auto layer = static_cast< int32_t >(vertices_in.front().position_.z * 20.0f);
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

   UpdateDescriptors();

   // Only increase the counter if we're not reusing the slot
   if (std::cmp_equal(numObjects, layerIdx))
   {
      numObjects++;
   }

   ++renderData->totalNumMeshes;

   SubmitMeshData(static_cast< uint32_t >(idx), textures_in, modelMat, color, material, sheetFrame);
   updateVertexBuffer_ = true;
   renderLayersChanged_.push_back(layer);

   return {.idx = idx, .layer = layer, .layerIdx = layerIdx};
}

void
SubmitMeshData(const uint32_t idx, const TextureIDs& ids, const glm::mat4& modelMat,
               const glm::vec4& color, const LightingMaterial& material,
               const SpriteSheetFrame& sheetFrame)
{
   auto& object = Data::renderData_[boundApplication_].perInstance.at(idx);
   object.model = modelMat;
   object.color = color;
   const auto lighting = SanitizeLighting(material);
   object.emissionOpacity = {lighting.emissionColor * lighting.emissionStrength,
                             lighting.receivesLight ? lighting.opacity : -lighting.opacity - 1.0f};
   object.texSamples.x = static_cast< float >(ids.at(0));
   object.texSamples.y = static_cast< float >(ids.at(1));
   // Shift normal-map ID by +1 so zero-initialized buffers mean "no normal map".
   object.texSamples.z = ids.at(2) >= 0 ? static_cast< float >(ids.at(2) + 1) : 0.0f;
   object.texSamples.w = PackSpriteSheetFrame(sheetFrame);

   auto& renderData = Data::renderData_[boundApplication_];
   for (auto& dirty : renderData.dirtyInstances)
   {
      dirty.push_back(idx);
   }
}

void
CreateLinePipeline()
{
   LineShader::CreateDescriptorSetLayout();
   LineShader::CreateDescriptorPool();
   LineShader::CreateDescriptorSets();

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

   EditorData::lineIndexBuffer =
      CreateIndexBuffer< INDICES_PER_LINE >(EditorData::lineIndices_, MAX_NUM_LINES);
}

void
CreateQuadBuffers()
{
   CreateQuadVertexBuffer();
   CreatePerInstanceBuffer();
}

void
RecreateQuadPipeline()
{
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
   CreateQuadBuffers();

   QuadShader::CreateDescriptorPool();
   QuadShader::CreateDescriptorSets();
   QuadShader::UpdateDescriptorSets();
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
         renderData.indices.at(layer).clear();

         renderData.vertexBuffer.at(layer).Destroy();
         renderData.vertices.at(layer).clear();

         renderData.verticesAvail.at(layer).reset();
         renderData.deletedObjs_.at(layer).clear();
         renderData.numMeshes.at(layer) = 0;

         if (!destroyPipeline)
         {
            renderData.vertices.at(layer).resize(MAX_NUM_VERTICES_PER_LAYER);
            renderData.indices.at(layer).resize(MAX_NUM_INDICES_PER_LAYER);
         }
      }
      renderData.totalNumMeshes = 0;

      for (size_t i = 0; i < renderData.uniformBuffers.size(); ++i)
      {
         renderData.uniformBuffers.at(i).Destroy();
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
         EditorData::lineIndices_.clear();

         if (EditorData::lineDescriptorPool != VK_NULL_HANDLE)
         {
            vkDestroyDescriptorPool(Data::vk_device, EditorData::lineDescriptorPool, nullptr);
            vkDestroyDescriptorSetLayout(Data::vk_device, EditorData::lineDescriptorSetLayout_,
                                         nullptr);

            EditorData::lineDescriptorPool = VK_NULL_HANDLE;
            EditorData::lineDescriptorSetLayout_ = VK_NULL_HANDLE;
            EditorData::lineDescriptorSets_.clear();
         }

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
      renderData.indices.at(layer).resize(MAX_NUM_INDICES_PER_LAYER);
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
   CreateRenderPass();
   QuadShader::CreateDescriptorSetLayout();
   renderData.radianceCascades.Create(renderData);
   const auto queueFamilies = FindQueueFamilies(Data::vk_physicalDevice, renderData.surface);
   renderData.gpuProfiler.Create(Data::vk_physicalDevice, Data::vk_device,
                                 queueFamilies.graphicsFamily);
   CreatePipeline< QuadShader, Vertex >("vert.spv", "frag.spv", PrimitiveType::TRIANGLE);
   CreateColorResources();
   CreateDepthResources();
   CreateFramebuffers();
   CreatePipelineCache();
   CreateSyncObjects();
}

void
Render(Application* app)
{
   LOOPER_PROFILE_SCOPE_CAT("Renderer::Render", ProfileCategory::Render);
   auto& renderData = Data::renderData_.at(boundApplication_);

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
   {
      LOOPER_PROFILE_SCOPE_CAT("Sync: Acquire Image", ProfileCategory::Sync);
      vkAcquireNextImageKHR(Data::vk_device, renderData.swapChain, UINT64_MAX,
                            imageAvailableSemaphores_.at(Data::currentFrame_), VK_NULL_HANDLE,
                            &imageIndex);
   }

   {
      LOOPER_PROFILE_SCOPE_CAT("Record CmdBuffer", ProfileCategory::Render);
      CreateCommandBuffers(app, imageIndex);
   }

   VkSubmitInfo submitInfo = {};
   submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;

   auto waitStages =
      std::to_array< const VkPipelineStageFlags >({VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT});
   submitInfo.waitSemaphoreCount = 1;
   submitInfo.pWaitSemaphores = &imageAvailableSemaphores_.at(Data::currentFrame_);
   submitInfo.pWaitDstStageMask = waitStages.data();

   submitInfo.commandBufferCount = 1;
   submitInfo.pCommandBuffers = &Data::commandBuffers.at(Data::currentFrame_);

   submitInfo.signalSemaphoreCount = 1;
   submitInfo.pSignalSemaphores = &renderData.renderFinishedSemaphores.at(imageIndex);

   vkResetFences(Data::vk_device, 1, &inFlightFences_.at(Data::currentFrame_));

   {
      LOOPER_PROFILE_SCOPE_CAT("Queue Submit", ProfileCategory::Render);
      vk_check_error(vkQueueSubmit(Data::vk_graphicsQueue, 1, &submitInfo,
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

   {
      LOOPER_PROFILE_SCOPE_CAT("Sync: Present", ProfileCategory::Sync);
      vkQueuePresentKHR(presentQueue_, &presentInfo);
   }

   Data::currentFrame_ = GetNextFrame();
}

} // namespace looper::renderer
