#pragma once

#include "common.hpp"
#include "game_object.hpp"
#include "logger.hpp"
#include "renderer/sprite.hpp"
#include "weapon.hpp"

#include <array>
#include <memory>
#include <string>
#include <vector>

namespace looper {

class Enemy;

class Player : public GameObject
{
 public:
   Player(Application* game, const glm::vec3& position, const glm::ivec2& size,
          const std::string& sprite, const std::string& name = "Anonymous");

   Player(Application* game, const glm::vec2& position, const glm::ivec2& size,
          const std::string& sprite, const std::string& name = "Anonymous");

   Player() = default;

   void
   Setup(Application* game, const glm::vec2& position, const glm::ivec2& size,
         const std::string& sprite, const std::string& name = "Anonymous");

   // check if player got hit by enemy
   bool
   CheckCollision(const glm::vec2& bulletPosition, Enemy const* enemy, bool enemyShooting = true);

   // get centered (center of player's sprite) position on screen
   [[nodiscard]] glm::vec2
   GetScreenPosition() const;

   // get reload time of player's current weapon
   [[nodiscard]] float
   GetReloadTime() const;

   void
   ConfigureWeapons(const std::vector< std::string >& weaponNames);

   void
   SetRangedWeaponSlot(size_t slotIdx, WeaponType weaponType);

   [[nodiscard]] WeaponType
   GetRangedWeaponSlot(size_t slotIdx) const;

   [[nodiscard]] WeaponType
   GetConfiguredRangedWeaponSlot(size_t slotIdx) const;

   [[nodiscard]] bool
   HasWeapon(WeaponType weaponType) const;

   [[nodiscard]] bool
   HasWeaponSlot(int32_t idx) const;

   void
   LootDroppedWeapon(WeaponType weaponType, bool equipWeapon);

   void
   EquipArmedAnimation();

   // change player's current weapon slot (0 = Ranged Slot 1, 1 = Ranged Slot 2)
   void
   ChangeWeapon(int32_t idx);

   void
   CycleWeapon(int32_t delta);

   [[nodiscard]] int32_t
   GetCurrentWeaponIndex() const;

   [[nodiscard]] WeaponType
   GetCurrentWeaponType() const;

   [[nodiscard]] FireMode
   GetCurrentWeaponFireMode() const;

   [[nodiscard]] const Weapon*
   GetCurrentWeapon() const;

   // get player's current weapon range
   [[nodiscard]] float
   GetWeaponRange() const;

   // get player's current weapon's damage
   [[nodiscard]] int32_t
   GetWeaponDmg() const;

   [[nodiscard]] std::vector< std::string >
   GetWeapons() const;

   // shoot with current weapon; returns true when a round was fired
   bool
   Shoot();

   bool
   Reload();

   int32_t
   AwardLootAmmo(WeaponType weaponType);

   [[nodiscard]] int32_t
   GetReserveAmmo(AmmoType ammoType) const;

   [[nodiscard]] int32_t
   GetCurrentReserveAmmo() const;

   [[nodiscard]] const AmmoPool&
   GetAmmoPool() const;

   void
   Hit(int32_t dmg) override;

   void
   Respawn();

   void
   SetMovementState(bool moving, bool sprinting);

   void
   TriggerInteract();

   [[nodiscard]] bool
   IsAlive() const
   {
      return currentState_.currentHP_ > 0;
   }

   [[nodiscard]] int32_t
   GetHP() const
   {
      return currentState_.currentHP_;
   }

   [[nodiscard]] int32_t
   GetMaxHP() const
   {
      return maxHP_;
   }

   [[nodiscard]] SpriteCollisionShape
   GetMovementCollisionShape() const;

   [[nodiscard]] glm::vec2
   GetFallenRestingPosition() const;

 private:
   void
   ApplyConfiguredLoadout();

   [[nodiscard]] std::string
   ResolveBaseCharacterName() const;

   void
   UpdateInternal(bool isReverse) override;

   struct State
   {
      // speed at which the player moves
      // (any moving impairing effects should lower this value)
      float speed_ = {};

      // player's current health
      int32_t currentHP_ = 100;

      // player's velocity
      glm::vec2 velocity_ = {};

      // direction where player is looking
      float viewAngle_ = {};

      float hitFlashTimer_ = 0.0f;
      int32_t currentWeaponIdx_ = 0;
      std::array< WeaponState, PLAYER_RANGED_WEAPON_SLOTS > weaponStates_ = {};
      AmmoPool ammoPool_ = {};

      bool moving_ = false;
      bool sprinting_ = false;
      bool actionClipActive_ = false;

      bool hasDeathTransition_ = false;
      float deathTransitionElapsed_ = 0.0f;
      glm::vec2 deathStartPos_ = {};
      glm::vec2 deathTargetPos_ = {};
      float deathStartAngle_ = 0.0f;
      float deathTargetAngle_ = 0.0f;
      float deathStartScale_ = 1.0f;
      float deathTargetScale_ = 1.0f;
   };

   StateList< State > statesQueue_;
   State currentState_ = {};

   // player's 2 ranged weapon slots
   std::array< std::unique_ptr< Weapon >, PLAYER_RANGED_WEAPON_SLOTS > weapons_;

   // current weapon
   Weapon* currentWeapon_ = nullptr;

   // configured level-start ranged weapon slots (used for serialization, Editor UI, and Respawn)
   std::array< WeaponType, PLAYER_RANGED_WEAPON_SLOTS > configuredSlots_ = {WeaponType::KESTREL,
                                                                            WeaponType::MASTIFF};

   glm::vec2 spawnPosition_ = {};
   float standingLightingOpacity_ = 0.45f;

   // player's max health
   int32_t maxHP_ = 100;
};

} // namespace looper
