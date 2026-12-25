#pragma once

#include "renderer/buffer.hpp"
#include "renderer/vulkan_common.hpp"
#include "utils/profiler_ui.hpp"
#include "weapon.hpp"

#include <glm/glm.hpp>
#include <vk_mem_alloc.h>
#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <string>

struct ImGuiContext;
struct ImFont;

namespace looper {

struct HudWeaponSlot
{
   WeaponType type = WeaponType::NONE;
   std::string name = "None";
   int32_t reserveAmmo = 0;
};

struct GameHudSnapshot
{
   int32_t hp = 100;
   int32_t maxHp = 100;
   bool alive = true;

   WeaponType weaponType = WeaponType::KESTREL;
   std::string weaponName = "Kestrel";
   std::string ammoTypeName = "Pistol";
   FireMode fireMode = FireMode::SEMI_AUTO;
   int32_t ammoInMag = 12;
   int32_t magazineSize = 12;
   int32_t reserveAmmo = 36;
   std::array< HudWeaponSlot, PLAYER_RANGED_WEAPON_SLOTS > weaponSlots = {};
   int32_t activeWeaponSlot = -1;
   bool reloading = false;
   float reloadRemaining = 0.0f;
   float reloadDuration = 1.20f;

   float rewindSeconds = 0.0f;
   float maxRewindSeconds = 3.0f;
   bool rewinding = false;
   float rewindEffectIntensity = 0.0f;
   float rewindEffectTime = 0.0f;

   int32_t aliveEnemies = 0;
   int32_t totalEnemies = 0;

   glm::vec2 cursorPos = {0.0f, 0.0f};
   bool showCrosshair = false;
   bool leftMouseDown = false;
   float mouseWheelDelta = 0.0f;
   uint32_t fps = 0;
};

[[nodiscard]] float
ComputeHealthFraction(int32_t hp, int32_t maxHp);

[[nodiscard]] float
ComputeRewindFraction(float rewindSeconds, float maxRewindSeconds);

[[nodiscard]] float
ComputeReloadProgress(bool reloading, float reloadRemaining, float reloadDuration);

[[nodiscard]] bool
IsCursorInsideViewport(const glm::vec2& cursorPos, const glm::vec2& displaySize);

[[nodiscard]] float
ComputeCrosshairGap(WeaponType weaponType, bool reloading, float scale = 1.0f);

class GameHUD
{
 public:
   GameHUD() = default;
   ~GameHUD();

   GameHUD(const GameHUD&) = delete;
   GameHUD&
   operator=(const GameHUD&) = delete;
   GameHUD(GameHUD&&) = delete;
   GameHUD&
   operator=(GameHUD&&) = delete;

   void
   Init(float uiScale, float framebufferScale);

   void
   RefreshWeaponIcons();

   void
   BuildFrame(const glm::vec2& displaySize, const glm::vec2& framebufferScale,
              const GameHudSnapshot& snapshot);

   void
   Render(VkCommandBuffer commandBuffer);

   void
   Shutdown();

   void
   ToggleProfilerWindow();

   [[nodiscard]] bool
   IsProfilerWindowOpen() const
   {
      return profilerState_.open;
   }

   [[nodiscard]] bool
   WantsCaptureMouse() const
   {
      return wantsCaptureMouse_;
   }

   [[nodiscard]] bool
   IsInitialized() const
   {
      return initialized_;
   }

 private:
   void
   CreateResources(float uiScale, float framebufferScale);

   void
   CreatePipeline();

   void
   UpdateBuffers();

   VkDescriptorSet
   RegisterTextureDescriptor(const std::string& textureName);

   bool initialized_ = false;
   bool hasDrawData_ = false;
   bool wantsCaptureMouse_ = false;
   float uiScale_ = 1.0f;
   ProfilerUiState profilerState_ = {};

   ImGuiContext* imguiContext_ = nullptr;
   ImFont* regularFont_ = nullptr;
   ImFont* largeFont_ = nullptr;

   VkImage fontImage_ = VK_NULL_HANDLE;
   VmaAllocation fontAllocation_ = VK_NULL_HANDLE;
   VkImageView fontView_ = VK_NULL_HANDLE;
   VkSampler sampler_ = VK_NULL_HANDLE;

   VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
   VkDescriptorSetLayout descriptorSetLayout_ = VK_NULL_HANDLE;
   VkDescriptorSet fontDescriptorSet_ = VK_NULL_HANDLE;
   VkDescriptorSet kestrelDescriptorSet_ = VK_NULL_HANDLE;
   VkDescriptorSet mastiffDescriptorSet_ = VK_NULL_HANDLE;

   VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
   VkPipeline pipeline_ = VK_NULL_HANDLE;

   std::array< renderer::Buffer, renderer::MAX_FRAMES_IN_FLIGHT > vertexBuffers_ = {};
   std::array< renderer::Buffer, renderer::MAX_FRAMES_IN_FLIGHT > indexBuffers_ = {};
   std::array< int32_t, renderer::MAX_FRAMES_IN_FLIGHT > vertexCapacities_ = {};
   std::array< int32_t, renderer::MAX_FRAMES_IN_FLIGHT > indexCapacities_ = {};
};

} // namespace looper
