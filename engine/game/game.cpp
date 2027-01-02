#include "game.hpp"
#include "audio/audio_engine.hpp"
#include "enemy.hpp"
#include "renderer.hpp"
#include "renderer/vulkan_common.hpp"
#include "renderer/window/window.hpp"
#include "utils/file_manager.hpp"
#include "utils/profiler.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <thread>

namespace looper {

Game::~Game()
{
   if (currentLevel_)
   {
      currentLevel_->StopAudio();
   }
   window_.SetCursorHidden(false);
   hud_.Shutdown();
}

void
Game::MainLoop()
{
   const bool previousProfilerPaused = Profiler::IsPaused();
   Profiler::SetPaused(false);
   Profiler::ResetSession();

   if (currentLevel_)
   {
      const auto& simulation = GetConfig().simulation;
      const float targetTimeMs = simulation.TargetTimeMs();
      const float targetTimeMicro = simulation.TargetTimeMicro();

      auto singleFrameTimer = time::microseconds(0);
      timer_.ToggleTimer();

      while (IsRunning())
      {
         timer_.ToggleTimer();
         const auto elapsedMicro = timer_.GetMicroDeltaTime();
         singleFrameTimer += elapsedMicro;
         frameTimer_ += static_cast< float >(elapsedMicro.count()) * 1e-6f;

         const float maxAccumulatedMicro = std::max(targetTimeMicro * 4.0f, 100000.0f);
         if (singleFrameTimer.count() > maxAccumulatedMicro)
         {
            singleFrameTimer = time::microseconds(maxAccumulatedMicro);
         }

         if (singleFrameTimer.count() < targetTimeMicro)
         {
            const auto remainingMicro =
               static_cast< int64_t >(targetTimeMicro - singleFrameTimer.count());
            if (remainingMicro > 1500)
            {
               std::this_thread::sleep_for(std::chrono::microseconds(remainingMicro - 1000));
            }
            else
            {
               std::this_thread::yield();
            }
            continue;
         }

         Profiler::BeginFrame();
         {
            LOOPER_PROFILE_SCOPE_CAT("Input Poll", ProfileCategory::General);
            InputManager::PollEvents();
         }

         const auto dt = time::milliseconds(
            targetTimeMs * static_cast< float >(time::Timer::AreTimersRunning()));
         while (IsRunning() and (singleFrameTimer.count() >= targetTimeMicro))
         {
            {
               LOOPER_PROFILE_SCOPE_CAT("Game Update", ProfileCategory::Simulation);
               ProcessInput(dt);
            }

            {
               LOOPER_PROFILE_SCOPE_CAT("Work Queue", ProfileCategory::General);
               workQueue_.RunWorkUnits();
            }

            // Decrement frame timer for next simulation step
            singleFrameTimer -= time::microseconds(targetTimeMicro);
         }

         if (IsRunning() && windowInFocus_)
         {
            renderer::Render(this);
         }

         ++frames_;
         if (frameTimer_ >= 1.0f)
         {
            framesLastSecond_ = frames_;
            frameTimer_ = 0.0f;
            frames_ = 0;
         }

         Profiler::EndFrame();
      }
   }
   Profiler::ResetSession();
   Profiler::SetPaused(previousProfilerPaused);
   if (currentLevel_)
   {
      currentLevel_->StopAudio();
   }
   window_.SetCursorHidden(false);
   cursorHidden_ = false;
   InputManager::UnregisterFromInput(window_.GetWindowHandle(), this);
   hud_.Shutdown();
}


void
Game::Init(bool loadLevel)
{
   Profiler::SetThreadName("Main");
   isGame_ = true;

   const auto& config = GetConfig();
   const auto& display = config.gameDisplay;

   window_.Init(display, "Looper");
   window_.MakeFocus();
   window_.SetCursorHidden(true);
   cursorHidden_ = true;

   renderer::Initialize(window_.GetWindowHandle(), renderer::ApplicationType::GAME);
   audio::AudioEngine::Initialize(config.audio);

   const auto fbScale = window_.GetFramebufferScale();
   const float uiScale = ComputeUIScale(window_.GetSize(), window_.GetContentScale(), fbScale,
                                        display.uiScale);
   hud_.Init(uiScale, std::max(fbScale.x, fbScale.y));

   InputManager::Init(window_.GetWindowHandle());
   InputManager::RegisterForInput(window_.GetWindowHandle(), this);

   if (loadLevel)
   {
      // LoadLevel(m_levels[0]);
      LoadLevel((LEVELS_DIR / config.game.level).string());
   }

   m_state = GameState::GAME;
   m_initialized = true;
}

// glm::vec2
// Game::CheckBulletCollision(const glm::vec2& positon, float range)
//{
//    return currentLevel_->GetCollidedPosition(
//       positon, glm::clamp(positon + range, glm::vec2{0.0f, 0.0f},
//                           static_cast< glm::vec2 >(currentLevel_->GetSize())));
// }

void
Game::MoveGameObject(Object::ID gameObject, const glm::vec2& moveBy) const
{
   auto& object = currentLevel_->GetGameObjectRef(gameObject);
   const auto fromPosition = object.GetCenteredPosition();
   const auto destination = fromPosition + moveBy;

   const auto shape = (Object::GetTypeFromID(gameObject) == ObjectType::PLAYER)
                         ? currentLevel_->GetPlayer().GetMovementCollisionShape()
                         : object.GetSprite().GetCollisionShape();
   const auto actualMoveBy =
      currentLevel_->GetCollidedPosition(shape, destination, gameObject) - fromPosition;
   object.Move(actualMoveBy);
}

void
Game::KeyEvents() // NOLINT
{
   const auto floatDeltaTime = static_cast< float >(deltaTime_.count());
   const bool sprinting = InputManager::CheckKeyPressed(GLFW_KEY_LEFT_SHIFT);
   // Camera movement is disabled
   const auto cameraMovement = 0.05f * floatDeltaTime;
   const auto playerMovement = (sprinting ? 0.8f : 0.5f) * floatDeltaTime;

   auto playerMoveBy = glm::vec2();
   auto cameraMoveBy = glm::vec2();

   m_reverse = InputManager::CheckKeyPressed(GLFW_KEY_LEFT_CONTROL);

   if (!m_reverse)
   {
      auto& player = currentLevel_->GetPlayer();

      if (InputManager::CheckKeyPressed(GLFW_KEY_SPACE))
      {
         CenterCameraOnPlayer();
      }

      if (!player.IsAlive())
      {
         player.SetMovementState(false, false);
         return;
      }

      if (InputManager::CheckKeyPressed(GLFW_KEY_W))
      {
         playerMoveBy += glm::vec2(0, playerMovement);
         cameraMoveBy += glm::vec2(0, -cameraMovement);
      }
      if (InputManager::CheckKeyPressed(GLFW_KEY_S))
      {
         playerMoveBy += glm::vec2(0, -playerMovement);
         cameraMoveBy += glm::vec2(0, cameraMovement);
      }
      if (InputManager::CheckKeyPressed(GLFW_KEY_A))
      {
         playerMoveBy += glm::vec2(-playerMovement, 0);
         cameraMoveBy += glm::vec2(cameraMovement, 0);
      }
      if (InputManager::CheckKeyPressed(GLFW_KEY_D))
      {
         playerMoveBy += glm::vec2(playerMovement, 0);
         cameraMoveBy += glm::vec2(-cameraMovement, 0);
      }

      const bool playerMoved = glm::length(playerMoveBy) > 0.0f;
      player.SetMovementState(playerMoved, sprinting);

      if (playerMoved)
      {
         camera_.Move(glm::vec3{cameraMoveBy, 0.0f});
         MoveGameObject(player.GetID(), playerMoveBy);
      }

      const bool profilerCapturedMouse =
         hud_.IsProfilerWindowOpen() && hud_.WantsCaptureMouse();
      const bool triggerHeld =
         !profilerCapturedMouse
         && (leftMouseHeld_ || InputManager::CheckButtonPressed(GLFW_MOUSE_BUTTON_LEFT));
      if (triggerHeld && player.GetCurrentWeaponFireMode() == FireMode::AUTOMATIC)
      {
         (void)player.Shoot();
      }
   }
}

void
Game::MouseEvents()
{
   // const auto playerPos = m_player->GetCenteredPosition();
   // const auto mousePos = ScreenToGlobal(InputManager::GetMousePos());
   // const auto collided = currentLevel_->GetCollidedPosition(playerPos, mousePos);

   // Renderer::DrawLine(m_player->GetCenteredPosition(), collided, {0.8f, 0.0f, 0.3f, 1.0f});

   if (!m_reverse)
   {
      // value to control how fast should camera move
      constexpr int32_t multiplier = 1;

      // cursor's position from center of the screen to trigger camera movement
      constexpr float borderValue = 0.5f;
      constexpr float modifier = 1.f;

      const auto cameraMovement = modifier * floorf(static_cast< float >(deltaTime_.count()));
      auto cameraMoveBy = glm::vec2();
      const auto cursor = window_.GetCursorNormalized();

      if (cursor.x > borderValue)
      {
         const float someX = (cursor.x - borderValue) * static_cast< float >(multiplier);
         cameraMoveBy += glm::vec2(cameraMovement * someX, 0.0f);
      }
      else if (cursor.x < -borderValue)
      {
         const float someX = (cursor.x + borderValue) * static_cast< float >(multiplier);
         cameraMoveBy += glm::vec2(cameraMovement * someX, 0.0f);
      }
      if (cursor.y > borderValue)
      {
         const float someY = (cursor.y - borderValue) * static_cast< float >(multiplier);
         cameraMoveBy += glm::vec2(0.0f, cameraMovement * someY);
      }
      else if (cursor.y < -borderValue)
      {
         const float someY = (cursor.y + borderValue) * static_cast< float >(multiplier);
         cameraMoveBy += glm::vec2(0.0f, cameraMovement * someY);
      }
      if (glm::length(glm::vec2(cameraMoveBy)) > 0.0f)
      {
         camera_.Move(glm::vec3(cameraMoveBy, 0.0f));
      }
   }
}

void
Game::UpdateGameState()
{
   currentLevel_->Update(m_reverse);

   if (!m_reverse)
   {
      auto& player = currentLevel_->GetPlayer();
      if (player.IsAlive())
      {
         const auto playerShape = player.GetMovementCollisionShape();
         if (currentLevel_->IsShapeBlocked(playerShape, player.GetID()))
         {
            if (const auto freePos =
                   currentLevel_->FindNearestFreePosition(playerShape, player.GetID(), 32.0f);
                freePos.has_value())
            {
               player.Move(*freePos - playerShape.position);
            }
         }
      }
   }

   UpdateWindowTitle();

   const float dtSeconds = static_cast< float >(deltaTime_.count()) * 0.001f;
   currentLevel_->UpdateAudio(currentLevel_->GetPlayer().GetCenteredPosition(), dtSeconds, true,
                              m_reverse);
   currentLevel_->UpdateFogOfWarVisibility(dtSeconds, true);
}

void
Game::UpdateWindowTitle()
{
   if (!currentLevel_ || window_.GetWindowHandle() == nullptr)
   {
      return;
   }

   const auto& player = currentLevel_->GetPlayer();
   std::string title;
   if (!player.IsAlive())
   {
      title = "Looper | DOWN - Hold Left Ctrl to Rewind or Press Enter to Respawn";
   }
   else
   {
      const auto* weapon = player.GetCurrentWeapon();
      const auto aliveEnemies = std::ranges::count_if(
         currentLevel_->GetEnemies(), [](const Enemy& enemy) { return enemy.IsAlive(); });

      if (weapon != nullptr)
      {
         if (weapon->IsReloading())
         {
            title = fmt::format("Looper | {} [RELOADING] | HP {}/{} | Enemies {}",
                                weapon->GetName(), player.GetHP(), player.GetMaxHP(), aliveEnemies);
         }
         else
         {
            title = fmt::format("Looper | {} [{}/{}] | HP {}/{} | Enemies {}", weapon->GetName(),
                                weapon->GetAmmoInMag(), player.GetCurrentReserveAmmo(),
                                player.GetHP(), player.GetMaxHP(), aliveEnemies);
         }
      }
      else
      {
         title = fmt::format("Looper | HP {}/{} | Enemies {}", player.GetHP(), player.GetMaxHP(),
                             aliveEnemies);
      }
   }

   if (title != lastWindowTitle_)
   {
      lastWindowTitle_ = std::move(title);
      glfwSetWindowTitle(window_.GetWindowHandle(), lastWindowTitle_.c_str());
   }
}

void
Game::RenderFirstPass()
{
   // m_frameBuffer.BeginDrawingToTexture();

   currentLevel_->Render();

   // m_frameBuffer.EndDrawingToTexture();
}

void
Game::RenderSecondPass()
{
   // m_frameBuffer.DrawFrameBuffer();

   /* RenderText(std::to_string(m_deltaTime.count()) + " ms",
               glm::vec2(-GetWindowSize().x / 2.0f, (-GetWindowSize().y / 2.0f) + 20.0f),
      0.4f, glm::vec3(1.0f, 0.0f, 1.0f));*/
}

void
Game::LoadLevel(const std::string& pathToLevel)
{
   renderer::SetAppMarker(renderer::ApplicationType::GAME);

   currentLevel_ = std::make_shared< Level >();
   currentLevel_->Load(this, pathToLevel);

   window_.SyncSize();
   camera_.Create(glm::vec3(currentLevel_->GetPlayer().GetCenteredPosition(), 0.0f),
                  window_.GetSize(), renderer::Camera::originalLookAt,
                  renderer::Camera::originalUpVec, 5.0f, GetConfig().gameDisplay.viewHeight);
   camera_.SetZoomLimits(GAME_MIN_ZOOM_OUT, GAME_MAX_ZOOM_IN);
   camera_.SetLevelSize(currentLevel_->GetSize());
   rewindResource_.Reset();
   cameraShake_.Reset();
   currentShakeOffset_ = {0.0f, 0.0f};
   rewindEffectIntensity_ = 0.0f;
   rewindEffectTime_ = 0.0f;
   hud_.RefreshWeaponIcons();

   currentLevel_->UpdateFogOfWarVisibility(0.0f, true);
   const auto& player = currentLevel_->GetPlayer();
   const auto& fogSettings = currentLevel_->GetFogOfWarSettings();
   const auto levelSize = currentLevel_->GetSize();
   auto& renderData = renderer::GetRenderData();
   renderData.fogOfWar = {
      .viewerPos = player.GetCenteredPosition(),
      .worldBounds = {0.0f, 0.0f, static_cast< float >(std::max(levelSize.x, 1)),
                      static_cast< float >(std::max(levelSize.y, 1))},
      .playerRenderIdx = player.GetSprite().GetRenderIdx(),
      .settings = fogSettings,
      .active = fogSettings.enabled,
   };
   renderData.fogOfWarPass.ResetExplored();

   workQueue_.PushWorkUnit([this] { return windowInFocus_; },
                           [] { renderer::RecreateQuadPipeline(); });
}

glm::vec2
Game::GetWindowSize() const
{
   return window_.GetSize();
}

const glm::mat4&
Game::GetProjection() const
{
   return camera_.GetProjectionMatrix();
}

const glm::mat4&
Game::GetViewMatrix() const
{
   return camera_.GetViewMatrix();
}

float
Game::GetZoomLevel() const
{
   return camera_.GetZoomLevel();
}

glm::vec2
Game::GetCursor() const
{
   return window_.GetCursor();
}

glm::vec2
Game::GetCursorScreenPosition() const
{
   return window_.GetCursorScreenPosition(camera_.GetProjectionMatrix());
}

bool
Game::IsRunning() const
{
   return window_.IsRunning();
}

void
Game::ProcessInput(time::milliseconds deltaTime)
{
   deltaTime_ = deltaTime;

   MouseEvents();
   KeyEvents();
   HandleReverseLogic();
   UpdateGameState();

   const float dtSeconds = static_cast< float >(deltaTime_.count()) / 1000.0f;
   if (m_reverse)
   {
      cameraShake_.Reset();
      currentShakeOffset_ = {0.0f, 0.0f};
      rewindEffectIntensity_ = std::min(1.0f, rewindEffectIntensity_ + (dtSeconds * 10.0f));
   }
   else
   {
      currentShakeOffset_ = cameraShake_.Update(dtSeconds);
      rewindEffectIntensity_ = std::max(0.0f, rewindEffectIntensity_ - (dtSeconds * 8.0f));
   }

   if (rewindEffectIntensity_ > 1e-4f)
   {
      rewindEffectTime_ += dtSeconds;
   }

   auto& renderData =
      renderer::Data::renderData_.at(renderer::GetCurrentlyBoundType());
   renderData.viewMat =
      glm::translate(glm::mat4(1.0f), glm::vec3(-currentShakeOffset_, 0.0f))
      * camera_.GetViewMatrix();
   renderData.projMat = camera_.GetProjectionMatrix();
   renderData.postFx = {rewindEffectIntensity_, rewindEffectTime_, 1.0f, 0.0f};
   const auto& player = currentLevel_->GetPlayer();
   const auto& fogSettings = currentLevel_->GetFogOfWarSettings();
   const auto levelSize = currentLevel_->GetSize();
   renderData.fogOfWar = {
      .viewerPos = player.GetCenteredPosition(),
      .worldBounds = {0.0f, 0.0f, static_cast< float >(std::max(levelSize.x, 1)),
                      static_cast< float >(std::max(levelSize.y, 1))},
      .playerRenderIdx = player.GetSprite().GetRenderIdx(),
      .settings = fogSettings,
      .active = fogSettings.enabled,
   };
}

void
Game::TriggerWeaponCameraShake(const WeaponSpec& spec, const glm::vec2& shotDirection)
{
   if (m_reverse)
   {
      return;
   }
   cameraShake_.Trigger(spec.cameraShakeIntensity, spec.cameraShakeDuration, -shotDirection);
}

void
Game::KeyCallback(KeyEvent& event)
{
   if (event.action_ == GLFW_PRESS || event.action_ == GLFW_REPEAT)
   {
      if (currentLevel_ && (event.key_ == GLFW_KEY_EQUAL || event.key_ == GLFW_KEY_KP_ADD))
      {
         camera_.Zoom(1.0f);
         event.handled_ = true;
         return;
      }
      if (currentLevel_ && (event.key_ == GLFW_KEY_MINUS || event.key_ == GLFW_KEY_KP_SUBTRACT))
      {
         camera_.Zoom(-1.0f);
         event.handled_ = true;
         return;
      }
      if (currentLevel_ && (event.key_ == GLFW_KEY_0 || event.key_ == GLFW_KEY_KP_0))
      {
         camera_.ResetZoom();
         event.handled_ = true;
         return;
      }
   }

   if (event.action_ == GLFW_PRESS)
   {
      if (event.key_ == GLFW_KEY_ESCAPE)
      {
         currentLevel_->Quit();
         window_.ShutDown();

         event.handled_ = true;
      }
      else if (event.key_ == GLFW_KEY_F3)
      {
         hud_.ToggleProfilerWindow();
         event.handled_ = true;
      }
      else if (event.key_ == GLFW_KEY_E && !m_reverse && currentLevel_)
      {
         currentLevel_->GetPlayer().TriggerInteract();
         event.handled_ = true;
      }
      else if (event.key_ == GLFW_KEY_1 && !m_reverse && currentLevel_)
      {
         currentLevel_->GetPlayer().ChangeWeapon(0);
         event.handled_ = true;
      }
      else if (event.key_ == GLFW_KEY_2 && !m_reverse && currentLevel_)
      {
         currentLevel_->GetPlayer().ChangeWeapon(1);
         event.handled_ = true;
      }
      else if (event.key_ == GLFW_KEY_Q && !m_reverse && currentLevel_)
      {
         currentLevel_->GetPlayer().CycleWeapon(1);
         event.handled_ = true;
      }
      else if (event.key_ == GLFW_KEY_R && !m_reverse && currentLevel_)
      {
         (void)currentLevel_->GetPlayer().Reload();
         event.handled_ = true;
      }
      else if (event.key_ == GLFW_KEY_ENTER && !m_reverse && currentLevel_)
      {
         auto& player = currentLevel_->GetPlayer();
         if (!player.IsAlive())
         {
            player.Respawn();
            CenterCameraOnPlayer();
            event.handled_ = true;
         }
      }
   }
}

void
Game::MouseButtonCallback(MouseButtonEvent& event)
{
   if (event.button_ == GLFW_MOUSE_BUTTON_LEFT)
   {
      if (event.action_ == GLFW_PRESS)
      {
         leftMouseHeld_ = true;
         if (hud_.IsProfilerWindowOpen() && hud_.WantsCaptureMouse())
         {
            event.handled_ = true;
            return;
         }
         if (!m_reverse && currentLevel_)
         {
            (void)currentLevel_->GetPlayer().Shoot();
            event.handled_ = true;
         }
      }
      else if (event.action_ == GLFW_RELEASE)
      {
         leftMouseHeld_ = false;
      }
   }
}

void
Game::MouseScrollCallback(MouseScrollEvent& event)
{
   if (hud_.IsProfilerWindowOpen() && hud_.WantsCaptureMouse())
   {
      pendingHudWheelDelta_ += static_cast< float >(event.yOffset_);
      event.handled_ = true;
      return;
   }

   if (currentLevel_ && event.yOffset_ != 0.0)
   {
      camera_.Zoom(static_cast< float >(event.yOffset_));
      event.handled_ = true;
   }
}

bool
Game::IsReverse() const
{
   return m_reverse;
}

void
Game::HandleReverseLogic()
{
   const auto& sim = GetConfig().simulation;
   const float dtSeconds = static_cast< float >(deltaTime_.count()) / 1000.0f;

   if (m_reverse)
   {
      if (!rewindResource_.TryStepReverse(dtSeconds))
      {
         m_reverse = false;
      }
      else
      {
         const auto pos = cameraPositions_.GetLastState();
         camera_.SetCameraAtPosition(pos);
      }
   }
   else
   {
      const int32_t maxHistoryFrames = std::max(sim.MaxRewindFrames() - 1, 1);
      rewindResource_.StepForward(dtSeconds, maxHistoryFrames, sim.targetFps, sim.rewindSeconds,
                                  sim.rewindRechargeRate);
      cameraPositions_.PushState(camera_.GetPosition());
   }
}

GameHudSnapshot
Game::BuildHudSnapshot() const
{
   GameHudSnapshot snapshot;
   const auto& sim = GetConfig().simulation;
   const float maxRewindSeconds = std::max(sim.rewindSeconds, 0.5f);

   snapshot.rewindSeconds = std::clamp(rewindResource_.chargeSeconds, 0.0f, maxRewindSeconds);
   snapshot.maxRewindSeconds = maxRewindSeconds;
   snapshot.rewinding = m_reverse;
   snapshot.rewindEffectIntensity = rewindEffectIntensity_;
   snapshot.rewindEffectTime = rewindEffectTime_;

   const auto cursorPos = window_.GetCursor();
   const auto displaySize = glm::vec2(window_.GetSize());
   snapshot.cursorPos = cursorPos;
   snapshot.showCrosshair = windowInFocus_ && IsCursorInsideViewport(cursorPos, displaySize);
   snapshot.leftMouseDown = leftMouseHeld_;
   snapshot.mouseWheelDelta = pendingHudWheelDelta_;
   snapshot.fps = static_cast< uint32_t >(std::max(framesLastSecond_, 0));

   if (!currentLevel_)
   {
      return snapshot;
   }

   const auto& player = currentLevel_->GetPlayer();
   snapshot.hp = player.GetHP();
   snapshot.maxHp = player.GetMaxHP();
   snapshot.alive = player.IsAlive();

   snapshot.activeWeaponSlot = player.GetCurrentWeaponIndex();
   for (size_t i = 0; i < PLAYER_RANGED_WEAPON_SLOTS; ++i)
   {
      const auto slotType = player.GetRangedWeaponSlot(i);
      const auto& spec = GetWeaponSpec(slotType);
      snapshot.weaponSlots.at(i) = {
         .type = slotType,
         .name = std::string{spec.name},
         .reserveAmmo =
            (slotType != WeaponType::NONE) ? player.GetReserveAmmo(spec.ammoType) : 0,
      };
   }
   if (const auto* weapon = player.GetCurrentWeapon(); weapon != nullptr)
   {
      snapshot.weaponType = weapon->GetType();
      snapshot.weaponName = weapon->GetName();
      snapshot.ammoTypeName = std::string{AmmoTypeToName(weapon->GetAmmoType())};
      snapshot.fireMode = weapon->GetFireMode();
      snapshot.ammoInMag = weapon->GetAmmoInMag();
      snapshot.magazineSize = weapon->GetMagazineSize();
      snapshot.reserveAmmo = player.GetCurrentReserveAmmo();
      snapshot.reloading = weapon->IsReloading();
      snapshot.reloadRemaining = weapon->GetReloadRemaining();
      snapshot.reloadDuration = weapon->GetReloadTime();
   }
   else
   {
      snapshot.weaponType = WeaponType::NONE;
      snapshot.weaponName = "Unarmed";
      snapshot.ammoTypeName = "None";
      snapshot.ammoInMag = 0;
      snapshot.magazineSize = 0;
      snapshot.reserveAmmo = 0;
      snapshot.reloading = false;
      snapshot.reloadRemaining = 0.0f;
      snapshot.reloadDuration = 0.0f;
   }

   const auto& enemies = currentLevel_->GetEnemies();
   snapshot.totalEnemies = static_cast< int32_t >(enemies.size());
   snapshot.aliveEnemies = static_cast< int32_t >(
      std::ranges::count_if(enemies, [](const Enemy& enemy) { return enemy.IsAlive(); }));

   return snapshot;
}

void
Game::PrepareRender()
{
   RenderFirstPass();
   RenderSecondPass();
   {
      LOOPER_PROFILE_SCOPE_CAT("Game HUD Build", ProfileCategory::UI);
      hud_.BuildFrame(window_.GetSize(), window_.GetFramebufferScale(), BuildHudSnapshot());
   }
   pendingHudWheelDelta_ = 0.0f;

   const bool shouldHideCursor = !(hud_.IsProfilerWindowOpen() && hud_.WantsCaptureMouse());
   if (shouldHideCursor != cursorHidden_)
   {
      window_.SetCursorHidden(shouldHideCursor);
      cursorHidden_ = shouldHideCursor;
   }
}

void
Game::Render(VkCommandBuffer cmdBuffer)
{
   auto& renderData =
      renderer::Data::renderData_.at(renderer::GetCurrentlyBoundType());
   {
      const renderer::GpuProfiler::ScopedPass spritesPass(
         &renderData.gpuProfiler, cmdBuffer, renderer::Data::currentFrame_, "Scene Sprites");

      vkCmdBindPipeline(cmdBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, renderData.pipeline);

      auto offsets = std::to_array< const VkDeviceSize >({0});

      vkCmdBindDescriptorSets(cmdBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, renderData.pipelineLayout,
                              0, 1, &renderData.descriptorSets.at(renderer::Data::currentFrame_), 0,
                              nullptr);

      for (const uint32_t layer : renderer::LAYER_DRAW_ORDER)
      {
         const auto idx = static_cast< size_t >(layer);

         const auto& numObjects = renderData.numMeshes.at(idx);
         if (numObjects == 0)
         {
            continue;
         }

         vkCmdBindVertexBuffers(cmdBuffer, 0, 1, &renderData.vertexBuffer.at(idx).buffer_,
                                offsets.data());

         vkCmdBindIndexBuffer(cmdBuffer, renderData.indexBuffer.at(idx).buffer_, 0,
                              VK_INDEX_TYPE_UINT32);

         vkCmdDrawIndexed(cmdBuffer, renderData.numMeshes.at(idx) * renderer::INDICES_PER_SPRITE, 1,
                          0, 0, 0);
      }
   }

   {
      const renderer::GpuProfiler::ScopedPass hudPass(&renderData.gpuProfiler, cmdBuffer,
                                                      renderer::Data::currentFrame_, "Game HUD");
      hud_.Render(cmdBuffer);
   }
}

} // namespace looper
