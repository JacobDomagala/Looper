#include "application.hpp"
#include "combat.hpp"
#include "enemy.hpp"
#include "game.hpp"
#include "level.hpp"
#include "weapon.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <numbers>
#include <random>

namespace looper {
namespace {

constexpr float ENEMY_HIT_FLASH_DURATION_S = 0.10f;
constexpr float ENEMY_DEATH_SETTLE_DURATION_S = 0.45f;
constexpr float ENEMY_CHASE_MEMORY_S = 3.0f;
constexpr float ENEMY_COOLDOWN_MULTIPLIER = 1.8f;
constexpr float ENEMY_PROJECTILE_SPEED_SCALE = 0.65f;
constexpr float ENEMY_SPREAD_MULTIPLIER = 2.5f;
constexpr float ENEMY_MELEE_RANGE = 90.0f;
constexpr float ENEMY_MELEE_COOLDOWN_S = 0.85f;
constexpr int32_t ENEMY_MELEE_DAMAGE = 20;

float
SampleEnemySpread(float maxSpreadRadians)
{
   if (maxSpreadRadians <= 0.0f)
   {
      return 0.0f;
   }

   static thread_local std::mt19937 rng(std::random_device{}());
   std::uniform_real_distribution< float > dist(-maxSpreadRadians, maxSpreadRadians);
   return dist(rng);
}

glm::vec4
ComputeEnemyLastFrameUvRect(const SpriteAnimator& animator)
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

} // namespace

Enemy::Enemy(Application* context, const glm::vec2& pos, const glm::ivec2& size,
             const std::string& textureName, const std::vector< AnimationPoint >& keypoints,
             Animatable::ANIMATION_TYPE animationType)
   : GameObject(context, pos, size, textureName, ObjectType::ENEMY),
     initialPosition_(sprite_.GetPosition())
{
   SetAnimationType(animationType);
   currentState_.currentHP_ = maxHP_;
   currentState_.visionRange_ = 850.0f;
   currentState_.combatStarted_ = false;
   currentState_.viewAngle_ = sprite_.GetRotation();
   animationPoints_ = keypoints;

   animationStartPosition_ = initialPosition_;
   startAnimationPoint_.m_parent = GetID();
   startAnimationPoint_.m_end = initialPosition_;
   SetAnimationStartRotation(sprite_.GetRotation() + GetForwardAngleOffset());
   ResetAnimation();
}

void
Enemy::Setup(Application* context, const glm::vec2& pos, const glm::ivec2& size,
             const std::string& textureName, const std::vector< AnimationPoint >& keypoints,
             Animatable::ANIMATION_TYPE animationType, bool syncCollision)
{
   GameObject::Setup(context, pos, size, textureName, ObjectType::ENEMY, 1, syncCollision);
   SetAnimationType(animationType);

   initialPosition_ = sprite_.GetPosition();
   currentState_ = {};
   currentState_.currentHP_ = maxHP_;
   currentState_.visionRange_ = 850.0f;
   currentState_.combatStarted_ = false;
   currentState_.viewAngle_ = sprite_.GetRotation();
   weapon_ = Weapon(WeaponType::NONE);
   currentState_.weaponState_ = weapon_.GetState();
   animationPoints_ = keypoints;

   animationStartPosition_ = initialPosition_;
   startAnimationPoint_.m_parent = GetID();
   startAnimationPoint_.m_end = initialPosition_;
   SetAnimationStartRotation(sprite_.GetRotation() + GetForwardAngleOffset());
   ResetAnimation();
}

std::string
Enemy::ResolveBaseCharacterName() const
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
Enemy::EquipDefaultWeapon()
{
   const auto baseCharacter = ResolveBaseCharacterName();
   EquipWeapon(DefaultEnemyWeaponForCharacter(baseCharacter));
}

void
Enemy::EquipWeapon(WeaponType weaponType)
{
   weapon_ = Weapon(weaponType);
   currentState_.weaponState_ = weapon_.GetState();

   if (weaponType == WeaponType::NONE || appHandle_ == nullptr || !appHandle_->IsGame())
   {
      return;
   }

   const auto baseCharacter = ResolveBaseCharacterName();
   const auto armedCharacter = ResolveArmedAnimationCharacter(baseCharacter, weaponType);
   if (!armedCharacter.empty())
   {
      SwitchSpriteAnimationSet(ARMED_ANIMATION_SHEET, armedCharacter, "Idle", false);
   }
}

WeaponType
Enemy::GetWeaponType() const
{
   return weapon_.GetType();
}

void
Enemy::FaceDirection(const glm::vec2& direction)
{
   if (glm::length(direction) <= 1e-4f)
   {
      return;
   }

   const float rawAngle = glm::atan(direction.y, direction.x) - GetForwardAngleOffset();
   currentState_.viewAngle_ = std::remainder(rawAngle, 2.0f * std::numbers::pi_v< float >);
   sprite_.Rotate(currentState_.viewAngle_);
}

void
Enemy::DealWithPlayer(float dtSeconds)
{
   if (!IsAlive() || appHandle_ == nullptr || !appHandle_->IsGame())
   {
      return;
   }

   auto* const gameHandle = ConvertToGameHandle();
   auto& player = gameHandle->GetLevel().GetPlayer();
   if (!player.IsAlive())
   {
      if (!currentState_.isAtInitialPos_)
      {
         currentState_.action_ = ACTION::RETURNING;
         ReturnToInitialPosition();
      }
      else
      {
         currentState_.action_ = ACTION::IDLE;
         ClearPositions();
      }
      return;
   }

   const auto enemyPos = sprite_.GetPosition();
   const auto playerPosition = player.GetCenteredPosition();
   const glm::vec2 toPlayer = playerPosition - enemyPos;
   const float distanceToPlayer = glm::length(toPlayer);

   const bool playerInVision =
      (distanceToPlayer <= currentState_.visionRange_)
      && gameHandle->GetLevel().CheckCollisionAlongTheLine(enemyPos, playerPosition);

   if (playerInVision)
   {
      FaceDirection(toPlayer);
      currentState_.lastPlayersPos_ = playerPosition;
      currentState_.timeSinceCombatEnded_ = 0.0f;
      ResetAnimation();

      if (!currentState_.combatStarted_)
      {
         SetTargetShootPosition(playerPosition);
      }

      currentState_.timeSinceCombatStarted_ += dtSeconds;

      if (weapon_.GetType() != WeaponType::NONE)
      {
         const float effectiveRange = weapon_.GetRange() * 0.85f;
         if (distanceToPlayer <= effectiveRange)
         {
            currentState_.action_ = ACTION::SHOOTING;
            if (currentState_.timeSinceCombatStarted_ >= currentState_.reactionTime_)
            {
               SetTargetShootPosition(playerPosition);
               Shoot();
            }
         }
         else
         {
            currentState_.action_ = ACTION::CHASING_PLAYER;
            ChasePlayer();
         }
      }
      else
      {
         if (distanceToPlayer <= ENEMY_MELEE_RANGE)
         {
            currentState_.action_ = ACTION::SHOOTING;
            if (currentState_.meleeCooldown_ <= 0.0f)
            {
               currentState_.meleeCooldown_ = ENEMY_MELEE_COOLDOWN_S;
               const bool wasAlive = player.IsAlive();
               player.Hit(ENEMY_MELEE_DAMAGE);
               auto& combat = gameHandle->GetLevel().GetCombatSystem();
               const glm::vec2 dir = distanceToPlayer > 1e-4f
                                        ? (toPlayer / distanceToPlayer)
                                        : glm::vec2{1.0f, 0.0f};
               const bool mechanical =
                  IsMechanicalCharacter(player.GetSpriteAnimationConfig().character);
               combat.SpawnBloodImpact(playerPosition, dir, mechanical);
               combat.EmitEvent({
                  .type = CombatEventType::HIT_ACTOR,
                  .position = playerPosition,
                  .direction = dir,
                  .weaponType = WeaponType::NONE,
                  .sourceId = GetID(),
                  .targetId = player.GetID(),
                  .damage = ENEMY_MELEE_DAMAGE,
               });
               if (wasAlive && !player.IsAlive())
               {
                  const auto restingPos = player.GetFallenRestingPosition();
                  combat.SpawnBloodPool(restingPos, mechanical);
                  combat.SpawnDroppedWeapon(gameHandle->GetLevel(), restingPos, dir,
                                            player.GetCurrentWeaponType(),
                                            static_cast< float >(player.GetSize().x));
                  combat.EmitEvent({
                     .type = CombatEventType::ACTOR_DIED,
                     .position = playerPosition,
                     .direction = dir,
                     .weaponType = WeaponType::NONE,
                     .sourceId = GetID(),
                     .targetId = player.GetID(),
                     .damage = ENEMY_MELEE_DAMAGE,
                  });
               }
               if (spriteAnimator_.IsActive() && spriteAnimator_.SetClip("Interact", true))
               {
                  currentState_.actionClipActive_ = true;
               }
            }
         }
         else
         {
            currentState_.action_ = ACTION::CHASING_PLAYER;
            ChasePlayer();
         }
      }
   }
   else
   {
      currentState_.timeSinceCombatEnded_ += dtSeconds;

      if ((currentState_.action_ != ACTION::IDLE)
          && (currentState_.timeSinceCombatEnded_ < ENEMY_CHASE_MEMORY_S))
      {
         currentState_.action_ = ACTION::CHASING_PLAYER;
         ChasePlayer();
      }
      else
      {
         if (!currentState_.isAtInitialPos_)
         {
            currentState_.action_ = ACTION::RETURNING;
            ReturnToInitialPosition();
         }
         else
         {
            currentState_.action_ = ACTION::IDLE;
            ClearPositions();
         }
      }
   }
}

void
Enemy::AlertToPosition(const glm::vec2& position)
{
   if (!IsAlive())
   {
      return;
   }

   currentState_.lastPlayersPos_ = position;
   currentState_.combatStarted_ = true;
   currentState_.timeSinceCombatEnded_ = 0.0f;
   currentState_.action_ = ACTION::CHASING_PLAYER;
   FaceDirection(position - sprite_.GetPosition());
}

void
Enemy::Hit(int32_t dmg)
{
   if (!IsAlive())
   {
      return;
   }

   const int32_t safeDmg = std::max(0, dmg);
   currentState_.currentHP_ = std::max(0, currentState_.currentHP_ - safeDmg);
   currentState_.hitFlashTimer_ = ENEMY_HIT_FLASH_DURATION_S;
   SetColor({1.0f, 0.25f, 0.25f, 1.0f});

   if (currentState_.currentHP_ <= 0)
   {
      currentState_.action_ = ACTION::DEAD;
      weapon_.CancelReload();

      auto lightingMat = sprite_.GetLightingMaterial();
      if (lightingMat.opacity > 0.0f)
      {
         lightingMat.opacity = 0.0f;
         sprite_.SetLightingMaterial(lightingMat);
      }
      sprite_.ChangeRenderLayer(FALLEN_ACTOR_RENDER_LAYER, true);

      const float worldFacing = sprite_.GetRotation() + GetForwardAngleOffset();
      const auto baseCharacter = ResolveBaseCharacterName();
      const auto deathChar = ResolveDeathAnimationCharacter(baseCharacter, weapon_.GetType());
      if (!deathChar.empty())
      {
         const std::string_view deathClip =
            deathChar.ends_with("Destruction") ? "Destruction" : "Death";
         if (SwitchSpriteAnimationSet(COLLAPSE_ANIMATION_SHEET, deathChar, deathClip, true))
         {
            const float preferredAngle = std::remainder(worldFacing - GetForwardAngleOffset(),
                                                        2.0f * std::numbers::pi_v< float >);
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
            const glm::vec2 fallenBoxSize = ComputeOpaqueBoundingSize(
               mask, ComputeEnemyLastFrameUvRect(spriteAnimator_), finalQuadSize);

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
      }
      currentState_.actionClipActive_ = true;
      return;
   }

   const bool busyReloading = weapon_.IsReloading();
   if (!busyReloading && spriteAnimator_.IsActive() && spriteAnimator_.SetClip("Hit", true))
   {
      currentState_.actionClipActive_ = true;
   }
}

glm::ivec2
Enemy::GetInitialPosition() const
{
   return initialPosition_;
}

glm::vec2
Enemy::GetFallenRestingPosition() const
{
   return (!IsAlive() && currentState_.hasDeathTransition_) ? currentState_.deathTargetPos_
                                                            : sprite_.GetPosition();
}

bool
Enemy::Visible() const
{
   // Keep fallen enemies rendered and participating in updates so death animations finish
   // and time rewind can resurrect defeated enemies cleanly.
   return true;
}

void
Enemy::SetTargetShootPosition(const glm::vec2& targetPosition)
{
   currentState_.targetShootPosition_ = targetPosition;
   currentState_.combatStarted_ = true;
}

void
Enemy::Shoot()
{
   if (!IsAlive() || weapon_.GetType() == WeaponType::NONE || weapon_.IsReloading())
   {
      return;
   }

   auto* const gameHandle = ConvertToGameHandle();
   auto& combat = gameHandle->GetLevel().GetCombatSystem();
   const auto enemyPos = sprite_.GetPosition();
   const glm::vec2 toTarget = currentState_.targetShootPosition_ - enemyPos;
   const glm::vec2 aimDir =
      glm::length(toTarget) > 1e-4f
         ? glm::normalize(toTarget)
         : glm::vec2{std::cos(currentState_.viewAngle_ + GetForwardAngleOffset()),
                     std::sin(currentState_.viewAngle_ + GetForwardAngleOffset())};

   const auto attempt = weapon_.TryFire(ENEMY_COOLDOWN_MULTIPLIER);
   if (attempt == ShotAttemptResult::EMPTY_MAGAZINE)
   {
      if (weapon_.StartReload())
      {
         if (spriteAnimator_.IsActive() && spriteAnimator_.SetClip("Reload", true))
         {
            currentState_.actionClipActive_ = true;
         }
         combat.EmitEvent({
            .type = CombatEventType::RELOAD_STARTED,
            .position = enemyPos,
            .direction = aimDir,
            .weaponType = weapon_.GetType(),
            .sourceId = GetID(),
            .targetId = Object::INVALID_ID,
            .damage = 0,
         });
      }
      return;
   }

   if (attempt != ShotAttemptResult::FIRED)
   {
      return;
   }

   const auto& spec = weapon_.GetSpec();
   const glm::vec2 shotDir =
      ApplySpreadToDirection(aimDir, SampleEnemySpread(spec.spreadRadians * ENEMY_SPREAD_MULTIPLIER));
   const glm::vec2 muzzlePos =
      ComputeMuzzleWorldPosition(enemyPos, aimDir, sprite_.GetSize(), spec);

   combat.SpawnProjectile(gameHandle->GetLevel(), {
                                                     .shooterCenter = enemyPos,
                                                     .muzzlePosition = muzzlePos,
                                                     .direction = shotDir,
                                                     .weaponType = weapon_.GetType(),
                                                     .ownerId = GetID(),
                                                     .ownerType = ObjectType::ENEMY,
                                                     .speedOverride =
                                                        spec.projectileSpeed
                                                        * ENEMY_PROJECTILE_SPEED_SCALE,
                                                     .rangeOverride = spec.range,
                                                     .damageOverride =
                                                        std::max(10, spec.damage / 2),
                                                  });

   if (spriteAnimator_.IsActive() && spriteAnimator_.SetClip("Shoot", true))
   {
      currentState_.actionClipActive_ = true;
   }
}

void
Enemy::EnemyMove(const glm::vec2& moveBy)
{
   const bool hasMovement = glm::length(moveBy) > 1e-4f;
   if (appHandle_->IsGame() && hasMovement)
   {
      FaceDirection(moveBy);
   }

   if (hasMovement)
   {
      currentState_.movedThisFrame_ = true;
      Move(moveBy);
   }
}

bool
Enemy::MoveToPosition(const glm::vec2& targetPosition, bool exactPosition)
{
   bool destinationReached = false;

   auto* gameHandle = ConvertToGameHandle();

   const auto moveBy =
      currentState_.movementSpeed_ * static_cast< float >(gameHandle->GetDeltaTime().count());

   auto& pathFinder = gameHandle->GetLevel().GetPathfinder();

   const auto curPosition = sprite_.GetPosition();
   const auto tiles = pathFinder.GetPath(curPosition, targetPosition);

   if (!tiles.empty())
   {
      const glm::vec2 toNode = pathFinder.GetNodeFromID(tiles.back()).position_ - curPosition;
      if (glm::length(toNode) > 1e-4f)
      {
         EnemyMove(moveBy * glm::normalize(toNode));
      }
   }
   else if (exactPosition)
   {
      const glm::vec2 toDest = targetPosition - curPosition;
      const float dist = glm::length(toDest);
      constexpr float errorThreshold = 3.0f;
      if (dist < errorThreshold)
      {
         if (dist > 1e-4f)
         {
            EnemyMove(toDest);
         }
         destinationReached = true;
      }
      else
      {
         EnemyMove(moveBy * glm::normalize(toDest));
      }
   }

   return destinationReached;
}

void
Enemy::ChasePlayer()
{
   MoveToPosition(currentState_.lastPlayersPos_);

   currentState_.isAtInitialPos_ = false;
}

void
Enemy::ReturnToInitialPosition()
{
   currentState_.isAtInitialPos_ = MoveToPosition(initialPosition_, true);
}

void
Enemy::ClearPositions()
{
   currentState_.targetShootPosition_ = glm::vec2(0.0f, 0.0f);
   currentState_.combatStarted_ = false;
   currentState_.timeSinceCombatStarted_ = 0.0f;
   currentState_.timeSinceCombatEnded_ = 0.0f;
}

void
Enemy::UpdateInternal(bool isReverse)
{
   if (isReverse)
   {
      if (enemyStatesQueue_.GetNumFrames() > 0)
      {
         currentState_ = enemyStatesQueue_.GetLastState();
         weapon_.SetState(currentState_.weaponState_);
         const int32_t expectedLayer =
            IsAlive() ? STANDING_ACTOR_RENDER_LAYER : FALLEN_ACTOR_RENDER_LAYER;
         if (sprite_.GetRenderInfo().layer != expectedLayer)
         {
            sprite_.ChangeRenderLayer(expectedLayer, true);
         }
      }
      Animatable::UpdateAnimation(true);
      return;
   }

   const float dtSeconds =
      appHandle_ != nullptr ? (static_cast< float >(appHandle_->GetDeltaTime().count()) / 1000.0f)
                            : 0.0f;

   if (currentState_.hitFlashTimer_ > 0.0f)
   {
      currentState_.hitFlashTimer_ = std::max(0.0f, currentState_.hitFlashTimer_ - dtSeconds);
      const float flash =
         std::clamp(currentState_.hitFlashTimer_ / ENEMY_HIT_FLASH_DURATION_S, 0.0f, 1.0f);
      SetColor({1.0f, 1.0f - (0.75f * flash), 1.0f - (0.75f * flash), 1.0f});
   }
   else
   {
      SetColor({1.0f, 1.0f, 1.0f, 1.0f});
   }

   if (!IsAlive())
   {
      if (currentState_.hasDeathTransition_)
      {
         currentState_.deathTransitionElapsed_ =
            std::min(currentState_.deathTransitionElapsed_ + dtSeconds,
                     ENEMY_DEATH_SETTLE_DURATION_S);
         const float rawT =
            std::clamp(currentState_.deathTransitionElapsed_ / ENEMY_DEATH_SETTLE_DURATION_S, 0.0f,
                       1.0f);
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
         sprite_.Rotate(angle);
         sprite_.SetModifiers({.scale = {scale, scale}});
      }

      currentState_.weaponState_ = weapon_.GetState();
      enemyStatesQueue_.PushState(currentState_);
      Animatable::UpdateAnimation(false);
      return;
   }

   if (currentState_.meleeCooldown_ > 0.0f)
   {
      currentState_.meleeCooldown_ = std::max(0.0f, currentState_.meleeCooldown_ - dtSeconds);
   }

   if (weapon_.Update(dtSeconds) && appHandle_ != nullptr && appHandle_->IsGame())
   {
      const float facingAngle = currentState_.viewAngle_ + GetForwardAngleOffset();
      appHandle_->GetLevel().GetCombatSystem().EmitEvent({
         .type = CombatEventType::RELOAD_FINISHED,
         .position = sprite_.GetPosition(),
         .direction = {std::cos(facingAngle), std::sin(facingAngle)},
         .weaponType = weapon_.GetType(),
         .sourceId = GetID(),
         .targetId = Object::INVALID_ID,
         .damage = 0,
      });
   }

   currentState_.movedThisFrame_ = false;
   DealWithPlayer(dtSeconds);

   if (!currentState_.combatStarted_ && currentState_.isAtInitialPos_ && HasAnimation()
       && appHandle_ != nullptr)
   {
      const auto moveBy = Animate(appHandle_->GetDeltaTime());
      EnemyMove(moveBy);

      if (appHandle_->IsGame())
      {
         if (const auto animRot = GetAnimationRotation(); animRot.has_value())
         {
            const float viewAngle = std::remainder(*animRot - GetForwardAngleOffset(),
                                                   2.0f * std::numbers::pi_v< float >);
            currentState_.viewAngle_ = viewAngle;
            sprite_.Rotate(viewAngle);
         }
      }

      if (AnimationFinished())
      {
         const auto snapDelta = GetAnimationStartLocation() - GetPosition();
         if (glm::length(snapDelta) > 0.0f)
         {
            Move(snapDelta);
         }
      }
   }

   if (spriteAnimator_.IsActive())
   {
      const bool isReloading = weapon_.IsReloading();
      if (currentState_.actionClipActive_ && spriteAnimator_.IsFinished() && !isReloading)
      {
         currentState_.actionClipActive_ = false;
      }

      if (!currentState_.actionClipActive_)
      {
         switch (currentState_.action_)
         {
            case ACTION::CHASING_PLAYER: {
               if (!spriteAnimator_.SetClip("Run") && !spriteAnimator_.SetClip("Boost"))
               {
                  spriteAnimator_.SetClip("Walk");
               }
            }
            break;
            case ACTION::SHOOTING: {
               if (!spriteAnimator_.SetClip("Idle"))
               {
                  spriteAnimator_.SetClip(spriteAnimator_.GetConfig().clip);
               }
            }
            break;
            case ACTION::RETURNING: {
               if (!spriteAnimator_.SetClip("Walk"))
               {
                  spriteAnimator_.SetClip("Cruise");
               }
            }
            break;
            case ACTION::IDLE:
            case ACTION::DEAD:
            default: {
               if (currentState_.movedThisFrame_)
               {
                  if (!spriteAnimator_.SetClip("Walk"))
                  {
                     spriteAnimator_.SetClip("Cruise");
                  }
               }
               else if (!spriteAnimator_.SetClip("Idle") && !spriteAnimator_.SetClip("Hover"))
               {
                  spriteAnimator_.SetClip(spriteAnimator_.GetConfig().clip);
               }
            }
            break;
         }
      }
   }

   currentState_.weaponState_ = weapon_.GetState();
   enemyStatesQueue_.PushState(currentState_);

   Animatable::UpdateAnimation(false);
}

} // namespace looper
