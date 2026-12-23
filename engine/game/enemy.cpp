#include <application.hpp>
#include <enemy.hpp>
#include <game.hpp>
#include <level.hpp>
#include <utils/time/timer.hpp>
#include <weapon.hpp>

#include <cmath>
#include <numbers>
#include <random>

namespace looper {

Enemy::Enemy(Application* context, const glm::vec2& pos, const glm::ivec2& size,
             const std::string& textureName, const std::vector< AnimationPoint >& keypoints,
             Animatable::ANIMATION_TYPE animationType)
   : GameObject(context, pos, size, textureName, ObjectType::ENEMY),
     initialPosition_(sprite_.GetPosition())
{
   SetAnimationType(animationType);
   currentState_.currentHP_ = maxHP_;
   currentState_.visionRange_ = 1000.0f;

   currentState_.combatStarted_ = false;
   animationPoints_ = keypoints;

   timer_.ToggleTimer();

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
   currentState_.currentHP_ = maxHP_;
   currentState_.visionRange_ = 1000.0f;

   currentState_.combatStarted_ = false;
   animationPoints_ = keypoints;

   timer_.ToggleTimer();

   animationStartPosition_ = initialPosition_;
   startAnimationPoint_.m_parent = GetID();
   startAnimationPoint_.m_end = initialPosition_;
   SetAnimationStartRotation(sprite_.GetRotation() + GetForwardAngleOffset());
   ResetAnimation();
}

void
Enemy::DealWithPlayer()
{
   auto* gameHandle = ConvertToGameHandle();

   const auto playerPosition = gameHandle->GetPlayer().GetCenteredPosition();
   const auto playerInVision =
      gameHandle->GetLevel().CheckCollisionAlongTheLine(sprite_.GetPosition(), playerPosition);

   timer_.ToggleTimer();

   // player in enemy's sight of vision
   if (playerInVision)
   {
      currentState_.action_ = ACTION::SHOOTING;
      currentState_.lastPlayersPos_ = playerPosition;
      currentState_.timeSinceCombatEnded_ = time::milliseconds(0);
      ResetAnimation();

      if (currentState_.combatStarted_)
      {
         currentState_.timeSinceCombatStarted_ += timer_.GetFloatDeltaTime();

         if (currentState_.timeSinceCombatStarted_ > currentState_.reactionTime_)
         {
            Shoot();
            SetTargetShootPosition(playerPosition);
         }
      }
      else
      {
         SetTargetShootPosition(playerPosition);
      }
   }
   // player is out of range, clear enemy's 'memory'
   else
   {
      currentState_.timeSinceCombatEnded_ += timer_.GetMsDeltaTime();
      const auto chaseTime = time::seconds(3);

      if ((currentState_.action_ != ACTION::IDLE)
          && (currentState_.timeSinceCombatEnded_ < chaseTime))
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
   currentState_.timeSinceCombatEnded_ = time::milliseconds(0);
   currentState_.action_ = ACTION::CHASING_PLAYER;
}

void
Enemy::Hit([[maybe_unused]] int32_t dmg)
{
   // currentHP -= dmg;
   SetColor({1.0f, 0.0f, 0.0, 0.75f});
   if (spriteAnimator_.IsActive() && spriteAnimator_.SetClip("Hit", true))
   {
      currentState_.hitClipActive_ = true;
   }
}

glm::ivec2
Enemy::GetInitialPosition() const
{
   return initialPosition_;
}

bool
Enemy::Visible() const
{
   return (currentState_.currentHP_ > 0);
}

void
Enemy::SetTargetShootPosition(const glm::vec2& targetPosition)
{
   auto const playerSize = appHandle_->GetPlayer().GetSize();

   static thread_local std::mt19937 mt(std::random_device{}());
   std::uniform_real_distribution< double > dist(1.0, 10.0);

   // compute small offset value which simulates the 'aim wiggle'
   auto const xOffset = fmod(dist(mt), playerSize.x) + (-playerSize.x / 2.0);
   auto const yOffset = fmod(dist(mt), playerSize.y) + (-playerSize.y / 2.0);

   currentState_.targetShootPosition_ = (targetPosition + glm::vec2(xOffset, yOffset));
   currentState_.combatStarted_ = true;
}

void
Enemy::Shoot()
{
   currentState_.timeSinceLastShot_ += timer_.GetFloatDeltaTime();

   if (glm::length(appHandle_->GetPlayer().GetCenteredPosition() - glm::vec2(sprite_.GetPosition()))
       <= 300.0f)
   {
      if (currentState_.timeSinceLastShot_ >= 0.3f)
      {
         // Shoot
         currentState_.timeSinceLastShot_ = 0.0f;
      }
   }
   else
   {
      ChasePlayer();
   }
}

void
Enemy::EnemyMove(const glm::vec2& moveBy)
{
   const bool hasMovement = glm::length(moveBy) > 1e-4f;
   if (appHandle_->IsGame() && hasMovement)
   {
      const float rawAngle = glm::atan(moveBy.y, moveBy.x) - GetForwardAngleOffset();
      currentState_.viewAngle_ = std::remainder(rawAngle, 2.0f * std::numbers::pi_v< float >);
      sprite_.Rotate(currentState_.viewAngle_);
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

   auto const moveBy =
      currentState_.movementSpeed_ * static_cast< float >(gameHandle->GetDeltaTime().count());

   auto& pathFinder = gameHandle->GetLevel().GetPathfinder();

   const auto curPosition = sprite_.GetPosition();
   const auto tiles = pathFinder.GetPath(curPosition, targetPosition);

   if (!tiles.empty())
   {
      const auto moveVal =
         moveBy * glm::normalize(pathFinder.GetNodeFromID(tiles.back()).position_ - curPosition);
      EnemyMove(moveVal);
   }
   else if (exactPosition)
   {
      const auto moveVal = moveBy * glm::normalize(targetPosition - curPosition);
      EnemyMove(moveVal);

      constexpr auto errorTreshold = 3.0f;
      const auto distanceToDest = targetPosition - sprite_.GetPosition();

      // If Enemy is really close to target destination, just put it there
      if (glm::length(distanceToDest) < errorTreshold)
      {
         EnemyMove(distanceToDest);
         destinationReached = true;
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
   currentState_.timeSinceLastShot_ = 0.0f;
}

void
Enemy::UpdateInternal(bool isReverse)
{
   if (isReverse)
   {
      currentState_ = enemyStatesQueue_.GetLastState();
   }
   else
   {
      currentState_.movedThisFrame_ = false;
      DealWithPlayer();

      if (!currentState_.combatStarted_ && currentState_.isAtInitialPos_ && HasAnimation())
      {
         const auto moveBy = Animate(appHandle_->GetDeltaTime());
         EnemyMove(moveBy);

         if (appHandle_->IsGame())
         {
            if (const auto animRot = GetAnimationRotation(); animRot.has_value())
            {
               const float viewAngle = std::remainder(
                  *animRot - GetForwardAngleOffset(), 2.0f * std::numbers::pi_v< float >);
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
         if (currentState_.hitClipActive_ && spriteAnimator_.IsFinished())
         {
            currentState_.hitClipActive_ = false;
         }

         if (!currentState_.hitClipActive_)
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
                  if (!spriteAnimator_.SetClip("Interact"))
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

      enemyStatesQueue_.PushState(currentState_);
   }

   Animatable::UpdateAnimation(isReverse);
}

} // namespace looper
