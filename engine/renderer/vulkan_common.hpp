#pragma once

#include "buffer.hpp"
#include "gpu_profiler.hpp"
#include "radiance_cascades.hpp"
#include "types.hpp"
#include "utils/assert.hpp"
#include "vertex.hpp"

#include <array>
#include <bitset>
#include <fmt/format.h>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <vk_mem_alloc.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_core.h>

struct GLFWwindow;

namespace looper::renderer {

constexpr inline const char*
string_VkResult(VkResult input_value)
{
   switch (input_value)
   {
      case VK_ERROR_DEVICE_LOST:
         return "VK_ERROR_DEVICE_LOST";
      case VK_ERROR_EXTENSION_NOT_PRESENT:
         return "VK_ERROR_EXTENSION_NOT_PRESENT";
      case VK_ERROR_FEATURE_NOT_PRESENT:
         return "VK_ERROR_FEATURE_NOT_PRESENT";
      case VK_ERROR_FORMAT_NOT_SUPPORTED:
         return "VK_ERROR_FORMAT_NOT_SUPPORTED";
      case VK_ERROR_FRAGMENTATION_EXT:
         return "VK_ERROR_FRAGMENTATION_EXT";
      case VK_ERROR_FRAGMENTED_POOL:
         return "VK_ERROR_FRAGMENTED_POOL";
      case VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT:
         return "VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT";
      case VK_ERROR_INCOMPATIBLE_DISPLAY_KHR:
         return "VK_ERROR_INCOMPATIBLE_DISPLAY_KHR";
      case VK_ERROR_INCOMPATIBLE_DRIVER:
         return "VK_ERROR_INCOMPATIBLE_DRIVER";
      case VK_ERROR_INITIALIZATION_FAILED:
         return "VK_ERROR_INITIALIZATION_FAILED";
      case VK_ERROR_INVALID_DEVICE_ADDRESS_EXT:
         return "VK_ERROR_INVALID_DEVICE_ADDRESS_EXT";
      case VK_ERROR_INVALID_DRM_FORMAT_MODIFIER_PLANE_LAYOUT_EXT:
         return "VK_ERROR_INVALID_DRM_FORMAT_MODIFIER_PLANE_LAYOUT_EXT";
      case VK_ERROR_INVALID_EXTERNAL_HANDLE:
         return "VK_ERROR_INVALID_EXTERNAL_HANDLE";
      case VK_ERROR_INVALID_SHADER_NV:
         return "VK_ERROR_INVALID_SHADER_NV";
      case VK_ERROR_LAYER_NOT_PRESENT:
         return "VK_ERROR_LAYER_NOT_PRESENT";
      case VK_ERROR_MEMORY_MAP_FAILED:
         return "VK_ERROR_MEMORY_MAP_FAILED";
      case VK_ERROR_NATIVE_WINDOW_IN_USE_KHR:
         return "VK_ERROR_NATIVE_WINDOW_IN_USE_KHR";
      case VK_ERROR_NOT_PERMITTED_EXT:
         return "VK_ERROR_NOT_PERMITTED_EXT";
      case VK_ERROR_OUT_OF_DATE_KHR:
         return "VK_ERROR_OUT_OF_DATE_KHR";
      case VK_ERROR_OUT_OF_DEVICE_MEMORY:
         return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
      case VK_ERROR_OUT_OF_HOST_MEMORY:
         return "VK_ERROR_OUT_OF_HOST_MEMORY";
      case VK_ERROR_OUT_OF_POOL_MEMORY:
         return "VK_ERROR_OUT_OF_POOL_MEMORY";
      case VK_ERROR_SURFACE_LOST_KHR:
         return "VK_ERROR_SURFACE_LOST_KHR";
      case VK_ERROR_TOO_MANY_OBJECTS:
         return "VK_ERROR_TOO_MANY_OBJECTS";
      case VK_ERROR_VALIDATION_FAILED_EXT:
         return "VK_ERROR_VALIDATION_FAILED_EXT";
      case VK_EVENT_RESET:
         return "VK_EVENT_RESET";
      case VK_EVENT_SET:
         return "VK_EVENT_SET";
      case VK_INCOMPLETE:
         return "VK_INCOMPLETE";
      case VK_NOT_READY:
         return "VK_NOT_READY";
      case VK_SUBOPTIMAL_KHR:
         return "VK_SUBOPTIMAL_KHR";
      case VK_SUCCESS:
         return "VK_SUCCESS";
      case VK_TIMEOUT:
         return "VK_TIMEOUT";
      default:
         return "Unhandled VkResult";
   }
}

constexpr inline void
vk_check_error(VkResult vkResult, std::string_view errorMessage)
{
   if (vkResult != VK_SUCCESS)
   {
      utils::Assert(false,
                    fmt::format("{} Return value {}", errorMessage, string_VkResult(vkResult)));
   }
}


inline constexpr uint32_t NUM_LAYERS = 14;
inline constexpr float LAYER_0 = 0.00f;
inline constexpr float LAYER_1 = 0.05f;
inline constexpr float LAYER_2 = 0.10f;
inline constexpr float LAYER_3 = 0.15f;
inline constexpr float LAYER_4 = 0.20f;
inline constexpr float LAYER_5 = 0.25f;
inline constexpr float LAYER_6 = 0.30f;
inline constexpr float LAYER_7 = 0.35f;
inline constexpr float LAYER_8 = 0.40f;
inline constexpr float LAYER_9 = 0.45f;
inline constexpr float LAYER_10 = 0.50f;

// Dedicated gameplay layers strictly ordered between level tiles/props (layers 2..10, z >= 0.10)
// and standing living characters (layer 1, z = 0.05):
//   level tiles (2..10) < blood pools (11) < fallen bodies (12) < dropped loot (13) < living actors (1) < projectiles (0)
inline constexpr int32_t LAYER_BLOOD_POOL_INDEX = 11;
inline constexpr int32_t LAYER_FALLEN_ACTOR_INDEX = 12;
inline constexpr int32_t LAYER_LOOT_INDEX = 13;
inline constexpr float LAYER_BLOOD_POOL = 0.090f;
inline constexpr float LAYER_FALLEN_ACTOR = 0.080f;
inline constexpr float LAYER_LOOT = 0.065f;

inline constexpr std::array< float, NUM_LAYERS > LAYERS = {
   LAYER_0, LAYER_1, LAYER_2, LAYER_3, LAYER_4, LAYER_5,          LAYER_6,
   LAYER_7, LAYER_8, LAYER_9, LAYER_10, LAYER_BLOOD_POOL, LAYER_FALLEN_ACTOR, LAYER_LOOT,
};

// Back-to-front draw order (descending Z depth) for accurate alpha blending and depth layering.
inline constexpr std::array< uint32_t, NUM_LAYERS > LAYER_DRAW_ORDER = {
   10U,
   9U,
   8U,
   7U,
   6U,
   5U,
   4U,
   3U,
   2U,
   static_cast< uint32_t >(LAYER_BLOOD_POOL_INDEX),
   static_cast< uint32_t >(LAYER_FALLEN_ACTOR_INDEX),
   static_cast< uint32_t >(LAYER_LOOT_INDEX),
   1U,
   0U,
};

[[nodiscard]] constexpr int32_t
LayerIndexFromDepth(float depth)
{
   int32_t bestIdx = 0;
   float bestDiff = (depth >= LAYERS.at(0)) ? (depth - LAYERS.at(0)) : (LAYERS.at(0) - depth);
   for (uint32_t i = 1U; i < NUM_LAYERS; ++i)
   {
      const float z = LAYERS.at(i);
      const float diff = (depth >= z) ? (depth - z) : (z - depth);
      if (diff < bestDiff)
      {
         bestDiff = diff;
         bestIdx = static_cast< int32_t >(i);
      }
   }
   return bestIdx;
}

static constexpr uint32_t VERTICES_PER_SPRITE = 4;
static constexpr uint32_t INDICES_PER_SPRITE = 6;
static constexpr uint32_t MAX_SPRITES_PER_LAYER = 80000;
static constexpr size_t MAX_NUM_VERTICES_PER_LAYER = MAX_SPRITES_PER_LAYER * VERTICES_PER_SPRITE;
static constexpr size_t MAX_NUM_INDICES_PER_LAYER = MAX_SPRITES_PER_LAYER * INDICES_PER_SPRITE;
static constexpr size_t MAX_NUM_SPRITES = MAX_SPRITES_PER_LAYER * NUM_LAYERS;
static_assert(MAX_NUM_SPRITES * sizeof(PerInstanceBuffer) <= (128ULL * 1024ULL * 1024ULL),
              "PerInstanceBuffer SSBO must fit within 128 MiB");
static constexpr uint32_t MAX_NUM_TEXTURES = 512;
static constexpr uint32_t INDICES_PER_LINE = 2;
static constexpr uint32_t VERTICES_PER_LINE = 2;
inline constexpr uint32_t MAX_FRAMES_IN_FLIGHT = 2;
inline constexpr uint32_t MAX_NUM_LINES = 100000;

static constexpr bool ENABLE_VALIDATION = true;
static constexpr std::array< const char*, 1 > VALIDATION_LAYERS = {"VK_LAYER_KHRONOS_validation"};
static constexpr std::array< const char*, 1 > DEVICE_EXTENSIONS = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};

struct Vertex;

struct RenderInfo
{
   // perInstance index
   int32_t idx;

   // Layer number
   int32_t layer;

   // index in given layer
   int32_t layerIdx;
};

struct PushConstBlock
{
   glm::vec2 scale = {};
   glm::vec2 translate = {};
};

struct RenderData
{
   // Store this in case we have window minimized (to prevent extent being 0x0)
   glm::ivec2 windowSize_ = {};
   bool windowFocus_ = true;
   bool framebufferResized = false;

   std::array< std::vector< uint32_t >, NUM_LAYERS > deletedObjs_ = {};
   ////////////////////////////////////////////////////////////////////////
   //              RENDER LAYERS (from near 0.0 to far -0.9              //
   ////////////////////////////////////////////////////////////////////////

   // Vertex
   std::array< std::vector< Vertex >, NUM_LAYERS > vertices = {};
   std::array< std::bitset< MAX_SPRITES_PER_LAYER >, NUM_LAYERS > verticesAvail = {};

   std::array< Buffer, NUM_LAYERS > vertexBuffer = {};

   // Index
   std::array< Buffer, NUM_LAYERS > indexBuffer = {};

   std::array< uint32_t, NUM_LAYERS > numMeshes = {};
   uint32_t totalNumMeshes = {};

   /////////////////////////////////////
   //           VULKAN DATA           //
   /////////////////////////////////////

   // SSBO (PerInstanceBuffer)
   std::vector< PerInstanceBuffer > perInstance = {};
   std::array< Buffer, MAX_FRAMES_IN_FLIGHT > ssbo = {};
   std::array< std::vector< uint32_t >, MAX_FRAMES_IN_FLIGHT > dirtyInstances = {};
   std::array< bool, MAX_FRAMES_IN_FLIGHT > descriptorDirty = {};

   // UBO (UniformBufferObject)
   std::vector< Buffer > uniformBuffers{MAX_FRAMES_IN_FLIGHT};

   VkSurfaceKHR surface = VK_NULL_HANDLE;
   GLFWwindow* windowHandle = nullptr;

   // Swapchain
   VkSwapchainKHR swapChain = {};
   VkExtent2D swapChainExtent = {};
   std::vector< VkImage > swapChainImages = {MAX_FRAMES_IN_FLIGHT, VK_NULL_HANDLE};
   std::vector< VkSemaphore > renderFinishedSemaphores;
   std::vector< VkImageView > swapChainImageViews = {MAX_FRAMES_IN_FLIGHT, VK_NULL_HANDLE};

   // Quads and non UI stuff
   VkDescriptorSetLayout descriptorSetLayout = VK_NULL_HANDLE;
   VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
   std::vector< VkDescriptorSet > descriptorSets = {MAX_FRAMES_IN_FLIGHT, VK_NULL_HANDLE};

   VkFormat swapChainImageFormat = VK_FORMAT_UNDEFINED;
   VkFormat depthImageFormat = VK_FORMAT_UNDEFINED;

   VkPipeline pipeline = VK_NULL_HANDLE;
   VkPipelineCache pipelineCache = VK_NULL_HANDLE;
   VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;

   VkImage depthImage = VK_NULL_HANDLE;
   VmaAllocation depthImageAllocation = VK_NULL_HANDLE;
   VkImageView depthImageView = VK_NULL_HANDLE;

   VkImage colorImage = VK_NULL_HANDLE;
   VmaAllocation colorImageAllocation = VK_NULL_HANDLE;
   VkImageView colorImageView = VK_NULL_HANDLE;

   LightingSettings lighting = {};
   CascadeLayout cascadeLayout = {};
   std::unordered_map< uint32_t, DirectLightSource > directLights = {};
   RadianceCascades radianceCascades;
   GpuProfiler gpuProfiler;

   glm::mat4 viewMat = {};
   glm::mat4 projMat = {};
   glm::mat4 projNoZoomMat = {};
};

/*
 * This is storage for common Vulkan objects that are needed for numerous
 * function calls. All these fields are assigned by VulkanRenderer on Init
 * and should only be read from other modules.
 */
struct Data
{
   inline static VkInstance vk_instance = VK_NULL_HANDLE;
   inline static VkDevice vk_device = VK_NULL_HANDLE;
   inline static VmaAllocator vk_hAllocator = VK_NULL_HANDLE;
   inline static VkPhysicalDevice vk_physicalDevice = VK_NULL_HANDLE;
   inline static VkQueue vk_graphicsQueue = VK_NULL_HANDLE;
   inline static VkSampleCountFlagBits msaaSamples = VK_SAMPLE_COUNT_1_BIT;
   inline static uint32_t vulkanApiVersion_ = VK_API_VERSION_1_3;

   inline static VkCommandPool commandPool = VK_NULL_HANDLE;
   inline static std::vector< VkCommandBuffer > commandBuffers = {};

   inline static std::unordered_map< ApplicationType, RenderData > renderData_ = {};

   inline static uint32_t currentFrame_ = {};
};

inline uint32_t
GetNextFrame()
{
   return (Data::currentFrame_ + 1) % MAX_FRAMES_IN_FLIGHT;
}

struct EditorData
{
   // Lines
   inline static VkPipeline linePipeline_ = VK_NULL_HANDLE;
   inline static VkPipelineLayout linePipelineLayout_ = VK_NULL_HANDLE;
   inline static Buffer lineVertexBuffer = {};
   inline static Buffer lineIndexBuffer = {};
   inline static std::vector< LineVertex > lineVertices_ = {};
   inline static uint32_t numGridLines = {};
   inline static uint32_t numLines = {};
   inline static uint32_t curDynLineIdx = {};

   // UI
   inline static VkImage fontImage_ = VK_NULL_HANDLE;
   inline static VmaAllocation fontAllocation_ = VK_NULL_HANDLE;
   inline static VkImageView m_fontView = VK_NULL_HANDLE;
   inline static VkSampler sampler_ = VK_NULL_HANDLE;
   inline static VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
   inline static VkDescriptorSetLayout descriptorSetLayout_ = VK_NULL_HANDLE;
   inline static VkDescriptorSet descriptorSet_ = VK_NULL_HANDLE;

   inline static VkPipeline pipeline_ = VK_NULL_HANDLE;
   inline static VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;

   inline static PushConstBlock pushConstant_ = {};
   inline static std::vector< renderer::Buffer > vertexBuffer_ = {};
   inline static std::vector< renderer::Buffer > indexBuffer_ = {};
   inline static std::vector< int32_t > vertexCount_ = {};
   inline static std::vector< int32_t > indexCount_ = {};
};

} // namespace looper::renderer
