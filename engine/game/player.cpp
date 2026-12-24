#include "combat.hpp"
#include "enemy.hpp"
#include "game.hpp"
#include "level.hpp"
#include "player.hpp"
#include "renderer/texture.hpp"
#include "renderer/window/window.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <numbers>
#include <random>
#include <utility>

namespace looper {
namespace {

constexpr float PLAYER_HIT_FLASH_DURATION_S = 0.12f;
constexpr float PLAYER_DEATH_SETTLE_DURATION_S = 0.45f;

glm::vec4
ComputeLastFrameUvRect(const SpriteAnimator& animator)
{
   const auto* set = animator.GetAnimationSet();
   const auto* clip = animator.GetCurrentClip();
   if (set == nullptr || clip == nullptr || set->columns == 0U || set->rows == 0U)
   {
      return {0.0f, 0.0f, 1.0f, 1.0f};
   }

   const uint32_t totalCells = set->columns * set->rows;
   const uint32_t lastFrame =
      std::min(clip->startFrame + (clip->frameCount > 0U ? (clip->frameCount - 1U) : 0U),
               totalCells > 0U ? (totalCells - 1U) : 0U);
   const uint32_t col = lastFrame % set->columns;
   const uint32_t row = lastFrame / set->columns;
   const float invCols = 1.0f / static_cast< float >(set->columns);
   const float invRows = 1.0f / static_cast< float >(set->rows);
   return {
      static_cast< float >(col) * invCols,
      static_cast< float >(row) * invRows,
      static_cast< float >(col + 1U) * invCols,
      static_cast< float >(row + 1U) * invRows,
   };
}

float
SamplePlayerSpread(float maxSpreadRadians)
{
   if (maxSpreadRadians <= 0.0f)
   {
      return 0.0f;
   }

   static thread_local std::mt19937 rng(std::random_device{}());
   std::uniform_real_distribution< float > dist(-maxSpreadRadians, maxSpreadRadians);
   return dist(rng);
}

} // namespace

Player::Player(Application* game, const glm::vec3& position, const glm::ivec2& size,
               const std::string& sprite, const std::string& name)
   : GameObject(game, position, size, sprite, ObjectType::PLAYER),
     weapons_{std::make_unique< Kestrel >(), std::make_unique< Mastiff >()},
     currentWeapon_(weapons_.at(0).get()),
     spawnPosition_(position.x, position.y)
{
   name_ = name;
   currentState_.velocity_ = {0.0f, 0.0f};
   currentState_.speed_ = 0.05f;
   currentState_.currentHP_ = maxHP_;
   currentState_.currentWeaponIdx_ = 0;

   currentState_.weaponStates_.at(0) = weapons_.at(0)->GetState();
   currentState_.weaponStates_.at(1) = weapons_.at(1)->GetState();
   currentState_.ammoPool_.ResetToDefaults();
}

Player::Player(Application* game, const glm::vec2& position, const glm::ivec2& size,
               const std::string& sprite, const std::string& name)
   : Player(game, glm::vec3{position, 0.01f}, size, sprite, name)
{
}

void
Player::Setup(Application* game, const glm::vec2& position, const glm::ivec2& size,
              const std::string& sprite, const std::string& name)
{
   GameObject::Setup(game, position, size, sprite, ObjectType::PLAYER, 1);

   spawnPosition_ = position;
   name_ = name;
   currentState_ = {};
   currentState_.velocity_ = {0.0f, 0.0f};
   currentState_.speed_ = 0.05f;
   currentState_.currentHP_ = maxHP_;
   currentState_.currentWeaponIdx_ = 0;

   weapons_.at(0) = std::make_unique< Kestrel >();
   weapons_.at(1) = std::make_unique< Mastiff >();
   currentState_.weaponStates_.at(0) = weapons_.at(0)->GetState();
   currentState_.weaponStates_.at(1) = weapons_.at(1)->GetState();
   currentState_.ammoPool_.ResetToDefaults();
   currentWeapon_ = weapons_.at(0).get();
}

bool
Player::CheckCollision(const glm::vec2& bulletPosition, [[maybe_unused]] Enemy const* enemy,
                       bool enemyShooting)
{
   if (glm::length(bulletPosition - glm::vec2(sprite_.GetPosition()))
       < (static_cast< float >(sprite_.GetSize().x)) / 2.5f)
   {
      if (enemyShooting)
      {
         Hit(10);
      }
      return false;
   }
   return true;
}

glm::vec2
Player::GetScreenPosition() const
{
   const glm::vec4 screenPosition =
      appHandle_->GetProjection() * glm::vec4(sprite_.GetPosition(), 0.0f, 1.0f);
   return {screenPosition.x, screenPosition.y};
}

std::string
Player::ResolveBaseCharacterName() const
{
   if (!spriteAnimator_.GetConfig().character.empty())
   {
      return StripWeaponOrStateSuffix(spriteAnimator_.GetConfig().character);
   }

   if (!baseTextureName_.empty())
   {
      std::string stem = std::filesystem::path(baseTextureName_).stem().string();
      constexpr std::string_view albedoSuffix = "_Albedo";
      if (stem.ends_with(albedoSuffix))
      {
         stem.resize(stem.size() - albedoSuffix.size());
      }
      return StripWeaponOrStateSuffix(stem);
   }

   return {};
}

void
Player::ConfigureWeapons(const std::vector< std::string >& weaponNames)
{
   weapons_.at(0) = std::make_unique< Kestrel >();
   weapons_.at(1) = std::make_unique< Mastiff >();

   int32_t initialSlot = 0;
   if (!weaponNames.empty() && WeaponTypeFromName(weaponNames.front()) == WeaponType::MASTIFF)
   {
      // Keep slot 0 = Kestrel (key 1), slot 1 = Mastiff (key 2), starting with Kestrel by default.
      initialSlot = 0;
   }

   currentState_.currentWeaponIdx_ = initialSlot;
   currentState_.weaponStates_.at(0) = weapons_.at(0)->GetState();
   currentState_.weaponStates_.at(1) = weapons_.at(1)->GetState();
   currentState_.ammoPool_.ResetToDefaults();
   currentWeapon_ = weapons_.at(static_cast< size_t >(initialSlot)).get();
}

void
Player::EquipArmedAnimation()
{
   if (appHandle_ == nullptr || !appHandle_->IsGame() || currentWeapon_ == nullptr)
   {
      return;
   }

   const auto baseCharacter = ResolveBaseCharacterName();
   const auto armedCharacter =
      ResolveArmedAnimationCharacter(baseCharacter, currentWeapon_->GetType());
   if (armedCharacter.empty())
   {
      return;
   }

   std::string_view preferredClip = "Idle";
   if (currentState_.sprinting_)
   {
      preferredClip = "Run";
   }
   else if (currentState_.moving_)
   {
      preferredClip = "Walk";
   }

   SwitchSpriteAnimationSet(ARMED_ANIMATION_SHEET, armedCharacter, preferredClip, false);
}

void
Player::Hit(int32_t dmg)
{
   if (!IsAlive())
   {
      return;
   }

   const int32_t safeDmg = std::max(0, dmg);
   currentState_.currentHP_ = std::max(0, currentState_.currentHP_ - safeDmg);
   currentState_.hitFlashTimer_ = PLAYER_HIT_FLASH_DURATION_S;
   sprite_.SetColor({1.0f, 0.25f, 0.25f, 1.0f});

   if (currentState_.currentHP_ <= 0)
   {
      if (currentWeapon_ != nullptr)
      {
         currentWeapon_->CancelReload();
      }

      auto lightingMat = sprite_.GetLightingMaterial();
      if (lightingMat.opacity > 0.0f)
      {
         standingLightingOpacity_ = lightingMat.opacity;
         lightingMat.opacity = 0.0f;
         sprite_.SetLightingMaterial(lightingMat);
      }
      sprite_.ChangeRenderLayer(FALLEN_ACTOR_RENDER_LAYER, true);

      const float worldFacing = currentState_.viewAngle_ + GetForwardAngleOffset();
      const auto baseCharacter = ResolveBaseCharacterName();
      const auto deathChar = ResolveDeathAnimationCharacter(
         baseCharacter,
         currentWeapon_ != nullptr ? currentWeapon_->GetType() : WeaponType::NONE);
      if (!deathChar.empty()
          && SwitchSpriteAnimationSet(COLLAPSE_ANIMATION_SHEET, deathChar, "Death", true))
      {
         const float preferredAngle =
            std::remainder(worldFacing - GetForwardAngleOffset(), 2.0f * std::numbers::pi_v< float >);
         currentState_.viewAngle_ = preferredAngle;
         sprite_.Rotate(preferredAngle);

         const float rawScale = spriteAnimator_.GetSizeMultiplier();
         const float targetScale = IsMechanicalCharacter(baseCharacter)
                                      ? rawScale
                                      : (rawScale * FALLEN_HUMAN_BODY_SCALE);
         const glm::vec2 finalQuadSize = sprite_.GetSize() * targetScale;
         const auto* tex = sprite_.GetTexture();
         const AlphaMask* mask = (tex != nullptr && tex->GetAlphaMask().IsValid())
                                    ? &tex->GetAlphaMask()
                                    : nullptr;
         const glm::vec2 fallenBoxSize =
            ComputeOpaqueBoundingSize(mask, ComputeLastFrameUvRect(spriteAnimator_), finalQuadSize);

         glm::vec2 targetPos = sprite_.GetPosition();
         float targetAngle = preferredAngle;
         if (appHandle_ != nullptr && appHandle_->HasLevel())
         {
            if (const auto placement = appHandle_->GetLevel().FindFreeFallenBodyPlacement(
                   sprite_.GetPosition(), fallenBoxSize, preferredAngle);
                placement.has_value())
            {
               targetPos = placement->position;
               targetAngle = placement->angle;
            }
         }

         currentState_.hasDeathTransition_ = true;
         currentState_.deathTransitionElapsed_ = 0.0f;
         currentState_.deathStartPos_ = sprite_.GetPosition();
         currentState_.deathTargetPos_ = targetPos;
         currentState_.deathStartAngle_ = preferredAngle;
         currentState_.deathTargetAngle_ = targetAngle;
         currentState_.deathStartScale_ = rawScale;
         currentState_.deathTargetScale_ = targetScale;
      }
      currentState_.actionClipActive_ = true;
      return;
   }

   const bool busyWithWeapon = currentWeapon_ != nullptr && currentWeapon_->IsReloading();
   if (!busyWithWeapon && spriteAnimator_.IsActive() && spriteAnimator_.SetClip("Hit", true))
   {
      currentState_.actionClipActive_ = true;
   }
}

void
Player::Respawn()
{
   currentState_.currentHP_ = maxHP_;
   currentState_.hitFlashTimer_ = 0.0f;
   currentState_.actionClipActive_ = false;
   currentState_.moving_ = false;
   currentState_.sprinting_ = false;
   currentState_.hasDeathTransition_ = false;
   currentState_.deathTransitionElapsed_ = 0.0f;

   for (size_t i = 0; i < weapons_.size(); ++i)
   {
      if (weapons_.at(i))
      {
         weapons_.at(i)->Reset();
         currentState_.weaponStates_.at(i) = weapons_.at(i)->GetState();
      }
   }
   currentState_.ammoPool_.ResetToDefaults();

   sprite_.SetInitialPosition(spawnPosition_);
   sprite_.SetColor({1.0f, 1.0f, 1.0f, 1.0f});
   auto lightingMat = sprite_.GetLightingMaterial();
   lightingMat.opacity = standingLightingOpacity_;
   sprite_.SetLightingMaterial(lightingMat);
   sprite_.ChangeRenderLayer(STANDING_ACTOR_RENDER_LAYER, true);
   EquipArmedAnimation();
   SyncCollision();
}

void
Player::SetMovementState(bool moving, bool sprinting)
{
   currentState_.moving_ = moving;
   currentState_.sprinting_ = moving && sprinting;
}

void
Player::TriggerInteract()
{
   if (!IsAlive())
   {
      return;
   }

   if (appHandle_ != nullptr && appHandle_->IsGame() && appHandle_->HasLevel())
   {
      WeaponType picked = WeaponType::NONE;
      if (appHandle_->GetLevel().GetCombatSystem().TryPickupDroppedWeapon(sprite_.GetPosition(),
                                                                          72.0f, picked))
      {
         (void)AwardLootAmmo(picked);
         const int32_t slotIdx = (picked == WeaponType::MASTIFF) ? 1 : 0;
         ChangeWeapon(slotIdx);
      }
   }

   if (currentWeapon_ != nullptr && currentWeapon_->IsReloading())
   {
      return;
   }

   if (spriteAnimator_.IsActive() && spriteAnimator_.SetClip("Interact", true))
   {
      currentState_.actionClipActive_ = true;
   }
}

int32_t
Player::AwardLootAmmo(WeaponType weaponType)
{
   const auto& spec = GetWeaponSpec(weaponType);
   return currentState_.ammoPool_.Add(spec.ammoType, spec.lootAmmoAward);
}

int32_t
Player::GetReserveAmmo(AmmoType ammoType) const
{
   return currentState_.ammoPool_.Get(ammoType);
}

int32_t
Player::GetCurrentReserveAmmo() const
{
   return currentWeapon_ != nullptr ? currentState_.ammoPool_.Get(currentWeapon_->GetAmmoType())
                                    : 0;
}

const AmmoPool&
Player::GetAmmoPool() const
{
   return currentState_.ammoPool_;
}

SpriteCollisionShape
Player::GetMovementCollisionShape() const
{
   if (spriteAnimator_.IsActive() && !baseTextureName_.empty()
       && renderer::TextureLibrary::HasTexture(baseTextureName_))
   {
      const auto* baseTex = renderer::TextureLibrary::GetTexture(baseTextureName_);
      const AlphaMask* mask = (baseTex != nullptr && baseTex->GetAlphaMask().IsValid())
                                 ? &baseTex->GetAlphaMask()
                                 : nullptr;
      return {
         .position = sprite_.GetPosition(),
         .size = sprite_.GetSize(),
         .angle = sprite_.GetRotation(),
         .uvRect = {0.0f, 0.0f, 1.0f, 1.0f},
         .alpha = 1.0f,
         .alphaMask = mask,
      };
   }

   return sprite_.GetCollisionShape();
}

glm::vec2
Player::GetFallenRestingPosition() const
{
   return (!IsAlive() && currentState_.hasDeathTransition_) ? currentState_.deathTargetPos_
                                                            : sprite_.GetPosition();
}

void
Player::UpdateInternal(bool isReverse)
{
   if (isReverse)
   {
      if (statesQueue_.GetNumFrames() > 0)
      {
         currentState_ = statesQueue_.GetLastState();
         for (size_t i = 0; i < weapons_.size(); ++i)
         {
            if (weapons_.at(i))
            {
               weapons_.at(i)->SetState(currentState_.weaponStates_.at(i));
            }
         }
         const size_t safeIdx =
            (currentState_.currentWeaponIdx_ >= 0
             && std::cmp_less(currentState_.currentWeaponIdx_, weapons_.size()))
               ? static_cast< size_t >(currentState_.currentWeaponIdx_)
               : 0U;
         currentWeapon_ = weapons_.at(safeIdx).get();
         const int32_t expectedLayer =
            IsAlive() ? STANDING_ACTOR_RENDER_LAYER : FALLEN_ACTOR_RENDER_LAYER;
         if (sprite_.GetRenderInfo().layer != expectedLayer)
         {
            sprite_.ChangeRenderLayer(expectedLayer, true);
         }
      }
      return;
   }

   const float dtSeconds =
      appHandle_ != nullptr ? (static_cast< float >(appHandle_->GetDeltaTime().count()) / 1000.0f)
                            : 0.0f;

   if (currentState_.hitFlashTimer_ > 0.0f)
   {
      currentState_.hitFlashTimer_ = std::max(0.0f, currentState_.hitFlashTimer_ - dtSeconds);
   }

   if (appHandle_ != nullptr && appHandle_->IsGame())
   {
      auto* const gameHandle = ConvertToGameHandle();

      if (IsAlive())
      {
         // Auto-loot nearby dropped weapon if the player has room for that ammo type.
         auto& combat = gameHandle->GetLevel().GetCombatSystem();
         const auto nearbyWeapon = combat.FindNearbyDroppedWeapon(sprite_.GetPosition(), 52.0f);
         if (nearbyWeapon != WeaponType::NONE)
         {
            const auto nearbyAmmoType = GetWeaponSpec(nearbyWeapon).ammoType;
            if (!currentState_.ammoPool_.IsFull(nearbyAmmoType))
            {
               WeaponType picked = WeaponType::NONE;
               if (combat.TryPickupDroppedWeapon(sprite_.GetPosition(), 52.0f, picked))
               {
                  (void)AwardLootAmmo(picked);
               }
            }
         }

         if (currentWeapon_ != nullptr
             && currentWeapon_->Update(dtSeconds, currentState_.ammoPool_))
         {
            gameHandle->GetLevel().GetCombatSystem().EmitEvent({
               .type = CombatEventType::RELOAD_FINISHED,
               .position = sprite_.GetPosition(),
               .direction = {std::cos(currentState_.viewAngle_ + GetForwardAngleOffset()),
                             std::sin(currentState_.viewAngle_ + GetForwardAngleOffset())},
               .weaponType = currentWeapon_->GetType(),
               .sourceId = GetID(),
               .targetId = Object::INVALID_ID,
               .damage = 0,
            });
         }

         const auto cursorPos = gameHandle->ScreenToGlobal(gameHandle->GetCursor());
         const auto spritePosition = sprite_.GetPosition();

         const float rawAngle =
            glm::atan(cursorPos.y - spritePosition.y, cursorPos.x - spritePosition.x)
            - GetForwardAngleOffset();
         currentState_.viewAngle_ =
            std::remainder(rawAngle, 2.0f * std::numbers::pi_v< float >);

         if (spriteAnimator_.IsActive())
         {
            const bool isReloading = currentWeapon_ != nullptr && currentWeapon_->IsReloading();
            if (currentState_.actionClipActive_ && spriteAnimator_.IsFinished() && !isReloading)
            {
               currentState_.actionClipActive_ = false;
            }

            if (!currentState_.actionClipActive_)
            {
               if (currentState_.sprinting_)
               {
                  if (!spriteAnimator_.SetClip("Run"))
                  {
                     spriteAnimator_.SetClip("Walk");
                  }
               }
               else if (currentState_.moving_)
               {
                  spriteAnimator_.SetClip("Walk");
               }
               else
               {
                  if (!spriteAnimator_.SetClip("Idle"))
                  {
                     spriteAnimator_.SetClip(spriteAnimator_.GetConfig().clip);
                  }
               }
            }
         }
      }
      else if (currentState_.hasDeathTransition_)
      {
         currentState_.deathTransitionElapsed_ =
            std::min(currentState_.deathTransitionElapsed_ + dtSeconds,
                     PLAYER_DEATH_SETTLE_DURATION_S);
         const float rawT =
            std::clamp(currentState_.deathTransitionElapsed_ / PLAYER_DEATH_SETTLE_DURATION_S,
                       0.0f, 1.0f);
         const float easedT = 1.0f - ((1.0f - rawT) * (1.0f - rawT));
         const glm::vec2 pos =
            glm::mix(currentState_.deathStartPos_, currentState_.deathTargetPos_, easedT);
         const float angleDelta = std::remainder(
            currentState_.deathTargetAngle_ - currentState_.deathStartAngle_,
            2.0f * std::numbers::pi_v< float >);
         const float angle = std::remainder(currentState_.deathStartAngle_ + (angleDelta * easedT),
                                            2.0f * std::numbers::pi_v< float >);
         const float scale =
            glm::mix(currentState_.deathStartScale_, currentState_.deathTargetScale_, easedT);

         currentState_.viewAngle_ = angle;
         sprite_.SetInitialPosition(pos);
         sprite_.SetModifiers({.scale = {scale, scale}});
      }
   }

   for (size_t i = 0; i < weapons_.size(); ++i)
   {
      if (weapons_.at(i))
      {
         currentState_.weaponStates_.at(i) = weapons_.at(i)->GetState();
      }
   }

   sprite_.Rotate(currentState_.viewAngle_);
   if (currentState_.hitFlashTimer_ > 0.0f)
   {
      const float flash = std::clamp(currentState_.hitFlashTimer_ / PLAYER_HIT_FLASH_DURATION_S,
                                     0.0f, 1.0f);
      sprite_.SetColor({1.0f, 1.0f - (0.75f * flash), 1.0f - (0.75f * flash), 1.0f});
   }
   else
   {
      sprite_.SetColor({1.0f, 1.0f, 1.0f, 1.0f});
   }

   statesQueue_.PushState(currentState_);
}

bool
Player::Shoot()
{
   if (!IsAlive() || currentWeapon_ == nullptr || appHandle_ == nullptr || !appHandle_->IsGame())
   {
      return false;
   }

   auto* const gameHandle = ConvertToGameHandle();
   auto& combat = gameHandle->GetLevel().GetCombatSystem();

   const auto shooterPos = sprite_.GetPosition();
   const auto cursorWorld = gameHandle->ScreenToGlobal(gameHandle->GetCursor());
   const glm::vec2 rawDir = cursorWorld - shooterPos;
   const float facingAngle = currentState_.viewAngle_ + GetForwardAngleOffset();
   const glm::vec2 aimDir =
      glm::length(rawDir) > 1e-4f
         ? glm::normalize(rawDir)
         : glm::vec2{std::cos(facingAngle), std::sin(facingAngle)};

   const auto attempt = currentWeapon_->TryFire();
   if (attempt == ShotAttemptResult::EMPTY_MAGAZINE)
   {
      combat.EmitEvent({
         .type = CombatEventType::DRY_FIRE,
         .position = shooterPos,
         .direction = aimDir,
         .weaponType = currentWeapon_->GetType(),
         .sourceId = GetID(),
         .targetId = Object::INVALID_ID,
         .damage = 0,
      });
      (void)Reload();
      return false;
   }

   if (attempt != ShotAttemptResult::FIRED)
   {
      return false;
   }

   const auto& spec = currentWeapon_->GetSpec();
   const glm::vec2 shotDir = ApplySpreadToDirection(aimDir, SamplePlayerSpread(spec.spreadRadians));
   const glm::vec2 muzzlePos =
      ComputeMuzzleWorldPosition(shooterPos, aimDir, sprite_.GetSize(), spec);

   combat.SpawnProjectile(gameHandle->GetLevel(), {
                                                     .shooterCenter = shooterPos,
                                                     .muzzlePosition = muzzlePos,
                                                     .direction = shotDir,
                                                     .weaponType = currentWeapon_->GetType(),
                                                     .ownerId = GetID(),
                                                     .ownerType = ObjectType::PLAYER,
                                                  });

   if (spriteAnimator_.IsActive() && spriteAnimator_.SetClip("Shoot", true))
   {
      currentState_.actionClipActive_ = true;
   }

   return true;
}

bool
Player::Reload()
{
   if (!IsAlive() || currentWeapon_ == nullptr)
   {
      return false;
   }

   const int32_t availableReserve = currentState_.ammoPool_.Get(currentWeapon_->GetAmmoType());
   if (!currentWeapon_->StartReload(availableReserve))
   {
      return false;
   }

   if (spriteAnimator_.IsActive() && spriteAnimator_.SetClip("Reload", true))
   {
      currentState_.actionClipActive_ = true;
   }

   if (appHandle_ != nullptr && appHandle_->IsGame() && appHandle_->HasLevel())
   {
      const float facingAngle = currentState_.viewAngle_ + GetForwardAngleOffset();
      appHandle_->GetLevel().GetCombatSystem().EmitEvent({
         .type = CombatEventType::RELOAD_STARTED,
         .position = sprite_.GetPosition(),
         .direction = {std::cos(facingAngle), std::sin(facingAngle)},
         .weaponType = currentWeapon_->GetType(),
         .sourceId = GetID(),
         .targetId = Object::INVALID_ID,
         .damage = 0,
      });
   }

   return true;
}

float
Player::GetReloadTime() const
{
   return currentWeapon_ != nullptr ? currentWeapon_->GetReloadTime() : 0.0f;
}

void
Player::ChangeWeapon(int32_t idx)
{
   if (!IsAlive() || idx < 0 || !std::cmp_less(idx, weapons_.size()))
   {
      return;
   }

   if (idx == currentState_.currentWeaponIdx_ && currentWeapon_ != nullptr)
   {
      return;
   }

   if (currentWeapon_ != nullptr)
   {
      currentWeapon_->CancelReload();
   }

   currentState_.currentWeaponIdx_ = idx;
   currentWeapon_ = weapons_.at(static_cast< size_t >(idx)).get();
   currentState_.actionClipActive_ = false;
   EquipArmedAnimation();

   if (appHandle_ != nullptr && appHandle_->IsGame() && appHandle_->HasLevel()
       && currentWeapon_ != nullptr)
   {
      const float facingAngle = currentState_.viewAngle_ + GetForwardAngleOffset();
      appHandle_->GetLevel().GetCombatSystem().EmitEvent({
         .type = CombatEventType::WEAPON_SWITCHED,
         .position = sprite_.GetPosition(),
         .direction = {std::cos(facingAngle), std::sin(facingAngle)},
         .weaponType = currentWeapon_->GetType(),
         .sourceId = GetID(),
         .targetId = Object::INVALID_ID,
         .damage = 0,
      });
   }
}

void
Player::CycleWeapon(int32_t delta)
{
   if (weapons_.empty())
   {
      return;
   }

   const auto count = static_cast< int32_t >(weapons_.size());
   const int32_t nextIdx = (((currentState_.currentWeaponIdx_ + delta) % count) + count) % count;
   ChangeWeapon(nextIdx);
}

int32_t
Player::GetCurrentWeaponIndex() const
{
   return currentState_.currentWeaponIdx_;
}

WeaponType
Player::GetCurrentWeaponType() const
{
   return currentWeapon_ != nullptr ? currentWeapon_->GetType() : WeaponType::NONE;
}

FireMode
Player::GetCurrentWeaponFireMode() const
{
   return currentWeapon_ != nullptr ? currentWeapon_->GetFireMode() : FireMode::SEMI_AUTO;
}

const Weapon*
Player::GetCurrentWeapon() const
{
   return currentWeapon_;
}

float
Player::GetWeaponRange() const
{
   return currentWeapon_ != nullptr ? currentWeapon_->GetRange() : 0.0f;
}

int32_t
Player::GetWeaponDmg() const
{
   return currentWeapon_ != nullptr ? currentWeapon_->GetDamage() : 0;
}

std::vector< std::string >
Player::GetWeapons() const
{
   std::vector< std::string > weapons{};

   for (const auto& weapon : weapons_)
   {
      if (weapon)
      {
         weapons.push_back(weapon->GetName());
      }
   }

   return weapons;
}

} // namespace looper
