#pragma once

#include "renderer/types.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace looper {

inline constexpr const char* ARMED_ANIMATION_SHEET = "Relay/Animation/Armed/sequences.json";
inline constexpr const char* COLLAPSE_ANIMATION_SHEET = "Relay/Animation/Collapse/sequences.json";
inline constexpr const char* AFTERMATH_ANIMATION_SHEET = "Relay/Animation/Aftermath/sequences.json";
inline constexpr const char* BLOOD_ANIMATION_SHEET = "Relay/Animation/Blood/sequences.json";
inline constexpr const char* PICKUP_ANIMATION_SHEET = "Relay/Animation/Pickups/sequences.json";

inline constexpr int32_t STANDING_ACTOR_RENDER_LAYER = 1;
inline constexpr int32_t BLOOD_POOL_RENDER_LAYER = renderer::LAYER_BLOOD_POOL_INDEX;
inline constexpr int32_t FALLEN_ACTOR_RENDER_LAYER = renderer::LAYER_FALLEN_ACTOR_INDEX;
inline constexpr int32_t DROPPED_LOOT_RENDER_LAYER = renderer::LAYER_LOOT_INDEX;
// Fallen human collapse sheets span full lying body length (~280-295 world units at 1.0x);
// scaling to 0.62x keeps fallen bodies (~170-182 units) proportional to vehicles, benches, and props.
inline constexpr float FALLEN_HUMAN_BODY_SCALE = 0.62f;

inline constexpr size_t PLAYER_RANGED_WEAPON_SLOTS = 2;

enum class WeaponType : uint8_t
{
   NONE = 0,
   KESTREL = 1,
   MASTIFF = 2
};

enum class AmmoType : uint8_t
{
   NONE = 0,
   PISTOL = 1,
   RIFLE = 2
};

enum class FireMode : uint8_t
{
   SEMI_AUTO = 0,
   AUTOMATIC = 1
};

enum class ShotAttemptResult : uint8_t
{
   FIRED = 0,
   ON_COOLDOWN,
   RELOADING,
   EMPTY_MAGAZINE,
   INVALID_WEAPON
};

struct WeaponSpec
{
   WeaponType type = WeaponType::NONE;
   AmmoType ammoType = AmmoType::NONE;
   std::string_view name = "None";
   std::string_view spriteSuffix = "";
   FireMode fireMode = FireMode::SEMI_AUTO;
   float range = 0.0f;
   float projectileSpeed = 0.0f;
   int32_t damage = 0;
   int32_t magazineSize = 0;
   int32_t startingReserveAmmo = 0;
   int32_t maxReserveAmmo = 0;
   int32_t lootAmmoAward = 0;
   float fireInterval = 0.25f;
   float reloadTime = 1.0f;
   float spreadRadians = 0.0f;
   float muzzleOffsetScale = 0.75f;
   glm::vec2 tracerSize = {32.0f, 5.0f};
   glm::vec4 tracerColor = {1.0f, 0.90f, 0.55f, 1.0f};
   glm::vec3 muzzleLightColor = {1.0f, 0.72f, 0.28f};
   float muzzleLightStrength = 4.0f;
   float muzzleLightRadius = 280.0f;
   float pickupDrawSize = 58.0f;
   float cameraShakeIntensity = 0.0f;
   float cameraShakeDuration = 0.0f;
};

struct AmmoPool
{
   int32_t pistolAmmo = 0;
   int32_t rifleAmmo = 0;

   [[nodiscard]] int32_t
   Get(AmmoType type) const;

   [[nodiscard]] int32_t
   GetMax(AmmoType type) const;

   int32_t
   Add(AmmoType type, int32_t amount);

   int32_t
   Consume(AmmoType type, int32_t requested);

   [[nodiscard]] bool
   IsFull(AmmoType type) const;

   void
   ResetToDefaults();
};

struct WeaponState
{
   WeaponType type = WeaponType::NONE;
   int32_t ammoInMag = 0;
   float cooldownRemaining = 0.0f;
   float reloadRemaining = 0.0f;
   bool reloading = false;
};

[[nodiscard]] const WeaponSpec&
GetWeaponSpec(WeaponType type);

// All selectable weapon types including WeaponType::NONE (for Editor inventory dropdowns).
[[nodiscard]] std::span< const WeaponType >
GetAllWeaponTypes();

// All equippable weapons excluding WeaponType::NONE (for weapon catalog / reference lists).
[[nodiscard]] std::span< const WeaponType >
GetAllAvailableWeapons();

[[nodiscard]] float
ComputePickupDrawSize(WeaponType type, float characterBaseSize = 120.0f);

[[nodiscard]] std::string
WeaponTypeToName(WeaponType type);

[[nodiscard]] std::string_view
AmmoTypeToName(AmmoType type);

[[nodiscard]] WeaponType
WeaponTypeFromName(std::string_view name);

[[nodiscard]] std::string
StripWeaponOrStateSuffix(std::string_view characterName);

[[nodiscard]] std::string
ResolveArmedAnimationCharacter(std::string_view baseCharacter, WeaponType weaponType);

[[nodiscard]] std::string
ResolveDeathAnimationCharacter(std::string_view baseCharacter, WeaponType weaponType);

[[nodiscard]] std::string
ResolveFallenAnimationCharacter(std::string_view baseCharacter);

[[nodiscard]] WeaponType
DefaultEnemyWeaponForCharacter(std::string_view baseCharacter);

class Weapon
{
 public:
   explicit Weapon(WeaponType type = WeaponType::KESTREL);

   virtual ~Weapon() = default;
   Weapon&
   operator=(const Weapon&) = default;
   Weapon&
   operator=(Weapon&&) = default;
   Weapon(const Weapon&) = default;
   Weapon(Weapon&&) = default;

   [[nodiscard]] WeaponType
   GetType() const;

   [[nodiscard]] AmmoType
   GetAmmoType() const;

   [[nodiscard]] const WeaponSpec&
   GetSpec() const;

   [[nodiscard]] const std::string&
   GetName() const;

   [[nodiscard]] FireMode
   GetFireMode() const;

   [[nodiscard]] int32_t
   GetAmmoNum() const;

   [[nodiscard]] int32_t
   GetAmmoInMag() const;

   [[nodiscard]] int32_t
   GetMagazineSize() const;

   [[nodiscard]] float
   GetReloadTime() const;

   [[nodiscard]] float
   GetReloadRemaining() const;

   [[nodiscard]] float
   GetFireInterval() const;

   [[nodiscard]] float
   GetRange() const;

   [[nodiscard]] float
   GetProjectileSpeed() const;

   [[nodiscard]] int32_t
   GetDamage() const;

   [[nodiscard]] bool
   IsReloading() const;

   [[nodiscard]] bool
   CanFire() const;

   [[nodiscard]] const WeaponState&
   GetState() const;

   void
   SetState(const WeaponState& state);

   ShotAttemptResult
   TryFire(float cooldownMultiplier = 1.0f);

   bool
   StartReload();

   bool
   StartReload(int32_t availableReserve);

   void
   CancelReload();

   // Advances cooldown and reload timers (unlimited reserve refill, used by enemies).
   bool
   Update(float deltaSeconds);

   // Advances cooldown and reload timers, drawing reload rounds from 'ammoPool'.
   bool
   Update(float deltaSeconds, AmmoPool& ammoPool);

   void
   Reset();

 private:
   std::string name_;
   WeaponState state_;
};

class Kestrel : public Weapon
{
 public:
   Kestrel() : Weapon(WeaponType::KESTREL)
   {
   }
};

class Mastiff : public Weapon
{
 public:
   Mastiff() : Weapon(WeaponType::MASTIFF)
   {
   }
};

} // namespace looper
