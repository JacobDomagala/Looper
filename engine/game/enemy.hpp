#pragma once

#include "animatable.hpp"
#include "common.hpp"
#include "game_object.hpp"
#include "weapon.hpp"

#include <string>
#include <vector>

namespace looper {

class Application;

class Enemy : public GameObject
{
 public:
   Enemy(Application* context, const glm::vec2& pos, const glm::ivec2& size,
         const std::string& textureName, const std::vector< AnimationPoint >& keypoints = {},
         Animatable::ANIMATION_TYPE animationType = Animatable::ANIMATION_TYPE::REVERSABLE);

   Enemy() = default;

   void
   Setup(Application* context, const glm::vec2& pos, const glm::ivec2& size,
         const std::string& textureName, const std::vector< AnimationPoint >& keypoints = {},
         Animatable::ANIMATION_TYPE animationType = Animatable::ANIMATION_TYPE::REVERSABLE,
         bool syncCollision = true);

   void
   EquipDefaultWeapon();

   void
   EquipWeapon(WeaponType weaponType);

   [[nodiscard]] WeaponType
   GetWeaponType() const;

   [[nodiscard]] bool
   Visible() const override;

   [[nodiscard]] bool
   IsAlive() const
   {
      return currentState_.currentHP_ > 0 && currentState_.action_ != ACTION::DEAD;
   }

   [[nodiscard]] int32_t
   GetHP() const
   {
      return currentState_.currentHP_;
   }

   void
   AlertToPosition(const glm::vec2& position);

   void
   Hit(int32_t dmg) override;

   void
   DealWithPlayer(float dtSeconds);

   [[nodiscard]] glm::ivec2
   GetInitialPosition() const;

   [[nodiscard]] glm::vec2
   GetFallenRestingPosition() const;

 private:
   enum class ACTION : uint8_t
   {
      IDLE,
      CHASING_PLAYER,
      SHOOTING,
      RETURNING,
      DEAD
   };

   [[nodiscard]] std::string
   ResolveBaseCharacterName() const;

   void
   FaceDirection(const glm::vec2& direction);

   void
   UpdateInternal(bool isReverse) override;

   bool
   MoveToPosition(const glm::vec2& targetPosition, bool exactPosition = false);

   void
   EnemyMove(const glm::vec2& moveBy);

   void
   Shoot();

   void
   ChasePlayer();

   void
   ReturnToInitialPosition();

   void
   ClearPositions();

   void
   SetTargetShootPosition(const glm::vec2& targetPosition);

   struct State
   {
      ACTION action_ = ACTION::IDLE;
      int32_t currentHP_ = {};
      glm::vec2 targetShootPosition_ = {};
      glm::vec2 targetMovePosition_ = {};

      glm::vec2 lastPlayersPos_ = {};

      bool isChasingPlayer_ = false;
      bool isAtInitialPos_ = true;

      float timeSinceCombatEnded_ = 0.0f;
      float timeSinceCombatStarted_ = 0.0f;
      float reactionTime_ = 0.35f;
      float movementSpeed_ = 0.35f;
      float visionRange_ = 850.0f;
      float hitFlashTimer_ = 0.0f;
      float meleeCooldown_ = 0.0f;

      WeaponState weaponState_ = {};

      bool combatStarted_ = false;
      float viewAngle_ = {};
      bool actionClipActive_ = false;
      bool movedThisFrame_ = false;

      bool hasDeathTransition_ = false;
      float deathTransitionElapsed_ = 0.0f;
      glm::vec2 deathStartPos_ = {};
      glm::vec2 deathTargetPos_ = {};
      float deathStartAngle_ = 0.0f;
      float deathTargetAngle_ = 0.0f;
      float deathStartScale_ = 1.0f;
      float deathTargetScale_ = 1.0f;
   };

   StateList< State > enemyStatesQueue_;
   State currentState_;
   Weapon weapon_{WeaponType::NONE};

   // total HP
   int32_t maxHP_ = 100;

   glm::vec2 initialPosition_ = {};
};

} // namespace looper
