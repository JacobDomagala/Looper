#pragma once

#include "application.hpp"
#include "game_hud.hpp"
#include "input_manager.hpp"
#include "level.hpp"
#include "logger.hpp"
#include "player.hpp"
#include "utils/time/timer.hpp"
#include "renderer/window/window.hpp"
#include "state_list.hpp"

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtx/transform.hpp>
#include <vector>

namespace looper {

struct RewindResource
{
   float chargeSeconds = 0.0f;
   int32_t recordedFrames = 0;

   void
   Reset()
   {
      chargeSeconds = 0.0f;
      recordedFrames = 0;
   }

   void
   StepForward(float dtSeconds, int32_t maxHistoryFrames, float targetFps, float maxRewindSeconds,
               float rechargeRate)
   {
      const int32_t safeMaxFrames = std::max(maxHistoryFrames, 1);
      if (recordedFrames < safeMaxFrames)
      {
         ++recordedFrames;
      }

      if (dtSeconds <= 0.0f)
      {
         return;
      }

      const float safeFps = std::max(targetFps, 1.0f);
      const float availableHistorySeconds = static_cast< float >(recordedFrames) / safeFps;
      const float ceiling = std::min(std::max(maxRewindSeconds, 0.0f), availableHistorySeconds);
      const float safeRate = std::clamp(rechargeRate, 0.01f, 1.0f);
      chargeSeconds = std::min(chargeSeconds + (dtSeconds * safeRate), ceiling);
   }

   bool
   TryStepReverse(float dtSeconds)
   {
      if (recordedFrames <= 0 || chargeSeconds <= 1e-4f)
      {
         chargeSeconds = 0.0f;
         return false;
      }

      --recordedFrames;
      chargeSeconds = std::max(0.0f, chargeSeconds - std::max(dtSeconds, 0.0f));
      return true;
   }
};

struct CameraShakeState
{
   float intensity = 0.0f;
   float duration = 0.0f;
   float elapsed = 0.0f;
   float phase = 0.0f;
   glm::vec2 kickDirection = {0.0f, 0.0f};

   void
   Reset()
   {
      intensity = 0.0f;
      duration = 0.0f;
      elapsed = 0.0f;
      kickDirection = {0.0f, 0.0f};
   }

   void
   Trigger(float newIntensity, float newDuration, const glm::vec2& recoilDirection)
   {
      if (newIntensity <= 0.0f || newDuration <= 0.0f)
      {
         return;
      }

      const float remainingFraction =
         (duration > 1e-4f && elapsed < duration) ? (1.0f - (elapsed / duration)) : 0.0f;
      const float remainingIntensity = intensity * remainingFraction;
      intensity = std::min(remainingIntensity + newIntensity, newIntensity * 1.45f);
      duration = std::max(newDuration, duration - elapsed);
      elapsed = 0.0f;
      phase += 1.6180339f;

      const float len = glm::length(recoilDirection);
      kickDirection = len > 1e-4f ? (recoilDirection / len) : glm::vec2{0.0f, 0.0f};
   }

   [[nodiscard]] glm::vec2
   Update(float dtSeconds)
   {
      if (intensity <= 1e-4f || duration <= 1e-4f)
      {
         Reset();
         return {0.0f, 0.0f};
      }

      elapsed += std::max(dtSeconds, 0.0f);
      if (elapsed >= duration)
      {
         Reset();
         return {0.0f, 0.0f};
      }

      const float t = std::clamp(elapsed / duration, 0.0f, 1.0f);
      const float decay = (1.0f - t) * (1.0f - t);
      const float waveT = phase + (elapsed * 78.0f);
      const glm::vec2 jitter = {std::sin(waveT * 1.37f), std::cos(waveT * 1.91f)};
      return (kickDirection * (intensity * 0.65f * decay))
             + (jitter * (intensity * 0.45f * decay));
   }
};

class Game : public Application
{
 public:
   // Capped game-mode zoom bounds: 0.70x (zoom out) to 1.50x (zoom in).
   static constexpr float GAME_MIN_ZOOM_OUT = -0.60f;
   static constexpr float GAME_MAX_ZOOM_IN = 1.00f;

   ~Game() override;

   void
   MainLoop() override;

   // Initialize Game using the global config (see LoadConfig)
   void
   Init(bool loadLevel = true);

   [[nodiscard]] bool
   IsReverse() const;

   void
   TriggerWeaponCameraShake(const WeaponSpec& spec, const glm::vec2& shotDirection);

   void
   ProcessInput(time::milliseconds deltaTime);

   void
   KeyCallback(KeyEvent& event) override;

   void
   MouseButtonCallback(MouseButtonEvent& event) override;

   void
   MouseScrollCallback(MouseScrollEvent& event) override;

   void
   PrepareRender() override;

   void
   Render(VkCommandBuffer cmdBuffer) override;

   [[nodiscard]] glm::vec2
   GetCursor() const;

   [[nodiscard]] glm::vec2
   GetCursorScreenPosition() const;

   void
   LoadLevel(const std::string& pathToLevel);

   [[nodiscard]] glm::vec2
   GetWindowSize() const override;

   [[nodiscard]] const glm::mat4&
   GetProjection() const override;

   [[nodiscard]] const glm::mat4&
   GetViewMatrix() const override;

   [[nodiscard]] float
   GetZoomLevel() const override;

 private:
   enum class GameState : uint8_t
   {
      MENU = 0,
      GAME
   };

   /**
    * \brief Check bullet collision along the line, starting from \c position
    * with length of \c range
    *
    * \return Returns collided position (or \c position + \c range if not collided)
    */
   //glm::vec2
   //CheckBulletCollision(const glm::vec2& positon, float range);

   /**
    * \brief Try to move GameObject \c gameObject by \c moveBy vector
    * \param[in] gameObject Object to move
    * \param[in] moveBy Movement vector
    */
   void
   MoveGameObject(Object::ID gameObject, const glm::vec2& moveBy) const;

   void
   KeyEvents();

   void
   MouseEvents();

   // Updates the internal states of each game object
   // Needed for reversing time
   void
   UpdateGameState();

   // draws to framebuffer (texture)
   void
   RenderFirstPass();

   // draws to screen
   void
   RenderSecondPass();

   void
   HandleReverseLogic();

   [[nodiscard]] GameHudSnapshot
   BuildHudSnapshot() const;

   void
   UpdateWindowTitle();

   [[nodiscard]] bool
   IsRunning() const override;

   bool m_initialized = false;
   bool leftMouseHeld_ = false;
   bool cursorHidden_ = false;
   float pendingHudWheelDelta_ = 0.0f;
   std::string lastWindowTitle_;
   GameHUD hud_ = {};

   // all maps
   std::vector< std::string > m_levels = {};

   // set to true when game runs in reverse mode
   bool m_reverse = false;

   // time-based rewind resource (default 3.0s capacity with slower forward recharge)
   RewindResource rewindResource_ = {};

   // subtle per-weapon camera recoil/shake (applied only to render view matrix, never recorded)
   CameraShakeState cameraShake_ = {};
   glm::vec2 currentShakeOffset_ = {0.0f, 0.0f};

   // smooth full-screen cyberpunk rewind shader & HUD overlay state
   float rewindEffectIntensity_ = 0.0f;
   float rewindEffectTime_ = 0.0f;

   // state of the game
   GameState m_state = GameState::GAME;

   StateList< glm::vec2 > cameraPositions_ = {};
};

} // namespace looper
