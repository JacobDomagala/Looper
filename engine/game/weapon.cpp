#include "weapon.hpp"
#include "sprite_animation.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <span>

namespace looper {
namespace {

constexpr WeaponSpec UNARMED_SPEC = {
   .type = WeaponType::NONE,
   .ammoType = AmmoType::NONE,
   .name = "None",
   .spriteSuffix = "",
   .fireMode = FireMode::SEMI_AUTO,
   .range = 0.0f,
   .projectileSpeed = 0.0f,
   .damage = 0,
   .magazineSize = 0,
   .startingReserveAmmo = 0,
   .maxReserveAmmo = 0,
   .lootAmmoAward = 0,
   .fireInterval = 0.25f,
   .reloadTime = 0.0f,
   .spreadRadians = 0.0f,
   .muzzleOffsetScale = 0.5f,
   .tracerSize = {0.0f, 0.0f},
   .tracerColor = {1.0f, 1.0f, 1.0f, 0.0f},
   .muzzleLightColor = {1.0f, 0.72f, 0.28f},
   .muzzleLightStrength = 0.0f,
   .muzzleLightRadius = 0.0f,
   .pickupDrawSize = 0.0f,
   .cameraShakeIntensity = 0.0f,
   .cameraShakeDuration = 0.0f,
};

// Kestrel: semi-auto sidearm matching Relay/Animation/Armed/*Kestrel* (Shoot 24fps/6f = 0.25s,
// Reload 15fps/18f = 1.20s).
constexpr WeaponSpec KESTREL_SPEC = {
   .type = WeaponType::KESTREL,
   .ammoType = AmmoType::PISTOL,
   .name = "Kestrel",
   .spriteSuffix = "Kestrel",
   .fireMode = FireMode::SEMI_AUTO,
   .range = 850.0f,
   .projectileSpeed = 2200.0f,
   .damage = 34,
   .magazineSize = 12,
   .startingReserveAmmo = 36,
   .maxReserveAmmo = 96,
   .lootAmmoAward = 12,
   .fireInterval = 0.25f,
   .reloadTime = 1.20f,
   .spreadRadians = 0.025f,
   .muzzleOffsetScale = 0.88f,
   .tracerSize = {34.0f, 5.0f},
   .tracerColor = {1.0f, 0.90f, 0.50f, 1.0f},
   .muzzleLightColor = {1.0f, 0.74f, 0.30f},
   .muzzleLightStrength = 4.5f,
   .muzzleLightRadius = 280.0f,
   .pickupDrawSize = 58.0f,
   .cameraShakeIntensity = 4.5f,
   .cameraShakeDuration = 0.085f,
};

// Mastiff: automatic rifle matching Relay/Animation/Armed/*Mastiff* (Shoot 24fps/6f = 0.25s,
// Reload 12fps/18f = 1.50s).
constexpr WeaponSpec MASTIFF_SPEC = {
   .type = WeaponType::MASTIFF,
   .ammoType = AmmoType::RIFLE,
   .name = "Mastiff",
   .spriteSuffix = "Mastiff",
   .fireMode = FireMode::AUTOMATIC,
   .range = 1250.0f,
   .projectileSpeed = 2800.0f,
   .damage = 25,
   .magazineSize = 24,
   .startingReserveAmmo = 48,
   .maxReserveAmmo = 144,
   .lootAmmoAward = 18,
   .fireInterval = 0.13f,
   .reloadTime = 1.50f,
   .spreadRadians = 0.045f,
   .muzzleOffsetScale = 1.12f,
   .tracerSize = {52.0f, 6.0f},
   .tracerColor = {1.0f, 0.72f, 0.30f, 1.0f},
   .muzzleLightColor = {1.0f, 0.65f, 0.22f},
   .muzzleLightStrength = 6.0f,
   .muzzleLightRadius = 380.0f,
   .pickupDrawSize = 152.0f,
   .cameraShakeIntensity = 9.5f,
   .cameraShakeDuration = 0.135f,
};

std::string
ToLowerAscii(std::string_view input)
{
   std::string out(input);
   std::ranges::transform(out, out.begin(), [](unsigned char ch) {
      return static_cast< char >(std::tolower(ch));
   });
   return out;
}

} // namespace

const WeaponSpec&
GetWeaponSpec(WeaponType type)
{
   switch (type)
   {
      case WeaponType::KESTREL:
         return KESTREL_SPEC;
      case WeaponType::MASTIFF:
         return MASTIFF_SPEC;
      case WeaponType::NONE:
      default:
         return UNARMED_SPEC;
   }
}

std::span< const WeaponType >
GetAllWeaponTypes()
{
   static constexpr std::array< WeaponType, 3 > ALL_TYPES = {
      WeaponType::NONE,
      WeaponType::KESTREL,
      WeaponType::MASTIFF,
   };
   return ALL_TYPES;
}

std::span< const WeaponType >
GetAllAvailableWeapons()
{
   static constexpr std::array< WeaponType, 2 > AVAILABLE_WEAPONS = {
      WeaponType::KESTREL,
      WeaponType::MASTIFF,
   };
   return AVAILABLE_WEAPONS;
}

float
ComputePickupDrawSize(WeaponType type, float characterBaseSize)
{
   const float baseSize = GetWeaponSpec(type).pickupDrawSize;
   if (baseSize <= 0.0f)
   {
      return 0.0f;
   }
   const float safeCharSize = std::max(characterBaseSize, 16.0f);
   return baseSize * (safeCharSize / 120.0f);
}

std::string
WeaponTypeToName(WeaponType type)
{
   return std::string{GetWeaponSpec(type).name};
}

std::string_view
AmmoTypeToName(AmmoType type)
{
   switch (type)
   {
      case AmmoType::PISTOL:
         return "Pistol";
      case AmmoType::RIFLE:
         return "Rifle";
      case AmmoType::NONE:
      default:
         return "None";
   }
}

int32_t
AmmoPool::Get(AmmoType type) const
{
   switch (type)
   {
      case AmmoType::PISTOL:
         return pistolAmmo;
      case AmmoType::RIFLE:
         return rifleAmmo;
      case AmmoType::NONE:
      default:
         return 0;
   }
}

int32_t
AmmoPool::GetMax(AmmoType type) const
{
   switch (type)
   {
      case AmmoType::PISTOL:
         return KESTREL_SPEC.maxReserveAmmo;
      case AmmoType::RIFLE:
         return MASTIFF_SPEC.maxReserveAmmo;
      case AmmoType::NONE:
      default:
         return 0;
   }
}

int32_t
AmmoPool::Add(AmmoType type, int32_t amount)
{
   if (amount <= 0)
   {
      return 0;
   }

   int32_t* bucket = nullptr;
   if (type == AmmoType::PISTOL)
   {
      bucket = &pistolAmmo;
   }
   else if (type == AmmoType::RIFLE)
   {
      bucket = &rifleAmmo;
   }
   if (bucket == nullptr)
   {
      return 0;
   }

   const int32_t cap = GetMax(type);
   const int32_t before = *bucket;
   *bucket = std::clamp(before + amount, 0, cap);
   return *bucket - before;
}

int32_t
AmmoPool::Consume(AmmoType type, int32_t requested)
{
   if (requested <= 0)
   {
      return 0;
   }

   int32_t* bucket = nullptr;
   if (type == AmmoType::PISTOL)
   {
      bucket = &pistolAmmo;
   }
   else if (type == AmmoType::RIFLE)
   {
      bucket = &rifleAmmo;
   }
   if (bucket == nullptr)
   {
      return 0;
   }

   const int32_t taken = std::min(*bucket, requested);
   *bucket -= taken;
   return taken;
}

bool
AmmoPool::IsFull(AmmoType type) const
{
   const int32_t cap = GetMax(type);
   return cap <= 0 || Get(type) >= cap;
}

void
AmmoPool::ResetToDefaults()
{
   pistolAmmo = KESTREL_SPEC.startingReserveAmmo;
   rifleAmmo = MASTIFF_SPEC.startingReserveAmmo;
}

WeaponType
WeaponTypeFromName(std::string_view name)
{
   const auto lower = ToLowerAscii(name);
   if (lower == "kestrel" || lower == "glock" || lower == "pistol")
   {
      return WeaponType::KESTREL;
   }
   if (lower == "mastiff" || lower == "sniper rifle" || lower == "rifle" || lower == "sniper")
   {
      return WeaponType::MASTIFF;
   }
   return WeaponType::NONE;
}

std::string
StripWeaponOrStateSuffix(std::string_view characterName)
{
   static constexpr std::array< std::string_view, 8 > suffixes = {
      "KestrelDeath", "MastiffDeath", "Destruction", "Kestrel",
      "Mastiff",      "Death",        "Fallen",      "Wreck",
   };

   std::string result(characterName);
   const std::span< const std::string_view > suffixView(suffixes);
   if (const auto match = std::ranges::find_if(
          suffixView,
          [&result](std::string_view suffix) {
             return result.size() > suffix.size() && result.ends_with(suffix);
          });
       match != suffixView.end())
   {
      result.resize(result.size() - match->size());
   }
   return result;
}

std::string
ResolveArmedAnimationCharacter(std::string_view baseCharacter, WeaponType weaponType)
{
   if (baseCharacter.empty() || weaponType == WeaponType::NONE)
   {
      return {};
   }

   const auto cleanBase = StripWeaponOrStateSuffix(baseCharacter);
   const auto& spec = GetWeaponSpec(weaponType);
   if (spec.spriteSuffix.empty())
   {
      return {};
   }

   std::string candidate = cleanBase;
   candidate += spec.spriteSuffix;
   if (SpriteAnimationLibrary::GetAnimationSet(ARMED_ANIMATION_SHEET, candidate) != nullptr)
   {
      return candidate;
   }

   return {};
}

std::string
ResolveDeathAnimationCharacter(std::string_view baseCharacter, WeaponType weaponType)
{
   if (baseCharacter.empty())
   {
      return {};
   }

   const auto cleanBase = StripWeaponOrStateSuffix(baseCharacter);
   if (weaponType != WeaponType::NONE)
   {
      const auto& spec = GetWeaponSpec(weaponType);
      if (!spec.spriteSuffix.empty())
      {
         std::string armedDeath = cleanBase;
         armedDeath += spec.spriteSuffix;
         armedDeath += "Death";
         if (SpriteAnimationLibrary::GetAnimationSet(COLLAPSE_ANIMATION_SHEET, armedDeath)
             != nullptr)
         {
            return armedDeath;
         }
      }
   }

   std::string unarmedDeath = cleanBase + "Death";
   if (SpriteAnimationLibrary::GetAnimationSet(COLLAPSE_ANIMATION_SHEET, unarmedDeath) != nullptr)
   {
      return unarmedDeath;
   }

   std::string destruction = cleanBase + "Destruction";
   if (SpriteAnimationLibrary::GetAnimationSet(COLLAPSE_ANIMATION_SHEET, destruction) != nullptr)
   {
      return destruction;
   }

   return {};
}

std::string
ResolveFallenAnimationCharacter(std::string_view baseCharacter)
{
   if (baseCharacter.empty())
   {
      return {};
   }

   const auto cleanBase = StripWeaponOrStateSuffix(baseCharacter);
   std::string fallen = cleanBase + "Fallen";
   if (SpriteAnimationLibrary::GetAnimationSet(AFTERMATH_ANIMATION_SHEET, fallen) != nullptr)
   {
      return fallen;
   }

   std::string wreck = cleanBase + "Wreck";
   if (SpriteAnimationLibrary::GetAnimationSet(AFTERMATH_ANIMATION_SHEET, wreck) != nullptr)
   {
      return wreck;
   }

   return {};
}

WeaponType
DefaultEnemyWeaponForCharacter(std::string_view baseCharacter)
{
   const auto cleanBase = StripWeaponOrStateSuffix(baseCharacter);
   if (cleanBase == "Mechanic" || cleanBase == "Hacker")
   {
      return WeaponType::MASTIFF;
   }
   if (cleanBase == "Courier" || cleanBase == "Medic" || cleanBase == "Chef"
       || cleanBase == "Commuter" || cleanBase == "Runner")
   {
      return WeaponType::KESTREL;
   }
   return WeaponType::NONE;
}

Weapon::Weapon(WeaponType type)
   : name_(GetWeaponSpec(type).name),
     state_{
        .type = type,
        .ammoInMag = GetWeaponSpec(type).magazineSize,
        .cooldownRemaining = 0.0f,
        .reloadRemaining = 0.0f,
        .reloading = false,
     }
{
}

WeaponType
Weapon::GetType() const
{
   return state_.type;
}

AmmoType
Weapon::GetAmmoType() const
{
   return GetSpec().ammoType;
}

const WeaponSpec&
Weapon::GetSpec() const
{
   return GetWeaponSpec(state_.type);
}

const std::string&
Weapon::GetName() const
{
   return name_;
}

FireMode
Weapon::GetFireMode() const
{
   return GetSpec().fireMode;
}

int32_t
Weapon::GetAmmoNum() const
{
   return state_.ammoInMag;
}

int32_t
Weapon::GetAmmoInMag() const
{
   return state_.ammoInMag;
}

int32_t
Weapon::GetMagazineSize() const
{
   return GetSpec().magazineSize;
}

float
Weapon::GetReloadTime() const
{
   return GetSpec().reloadTime;
}

float
Weapon::GetReloadRemaining() const
{
   return state_.reloadRemaining;
}

float
Weapon::GetFireInterval() const
{
   return GetSpec().fireInterval;
}

float
Weapon::GetRange() const
{
   return GetSpec().range;
}

float
Weapon::GetProjectileSpeed() const
{
   return GetSpec().projectileSpeed;
}

int32_t
Weapon::GetDamage() const
{
   return GetSpec().damage;
}

bool
Weapon::IsReloading() const
{
   return state_.reloading;
}

bool
Weapon::CanFire() const
{
   return state_.type != WeaponType::NONE && !state_.reloading && state_.cooldownRemaining <= 0.0f
          && state_.ammoInMag > 0;
}

const WeaponState&
Weapon::GetState() const
{
   return state_;
}

void
Weapon::SetState(const WeaponState& state)
{
   state_ = state;
   name_ = std::string{GetWeaponSpec(state_.type).name};
}

ShotAttemptResult
Weapon::TryFire(float cooldownMultiplier)
{
   if (state_.type == WeaponType::NONE)
   {
      return ShotAttemptResult::INVALID_WEAPON;
   }
   if (state_.reloading)
   {
      return ShotAttemptResult::RELOADING;
   }
   if (state_.cooldownRemaining > 0.0f)
   {
      return ShotAttemptResult::ON_COOLDOWN;
   }
   if (state_.ammoInMag <= 0)
   {
      return ShotAttemptResult::EMPTY_MAGAZINE;
   }

   --state_.ammoInMag;
   const float safeMultiplier = std::max(cooldownMultiplier, 0.1f);
   state_.cooldownRemaining = GetSpec().fireInterval * safeMultiplier;
   return ShotAttemptResult::FIRED;
}

bool
Weapon::StartReload()
{
   return StartReload(GetSpec().magazineSize);
}

bool
Weapon::StartReload(int32_t availableReserve)
{
   const auto& spec = GetSpec();
   if (state_.type == WeaponType::NONE || state_.reloading || state_.ammoInMag >= spec.magazineSize
       || availableReserve <= 0)
   {
      return false;
   }

   state_.reloading = true;
   state_.reloadRemaining = spec.reloadTime;
   return true;
}

void
Weapon::CancelReload()
{
   state_.reloading = false;
   state_.reloadRemaining = 0.0f;
}

bool
Weapon::Update(float deltaSeconds)
{
   if (deltaSeconds <= 0.0f)
   {
      return false;
   }

   if (state_.cooldownRemaining > 0.0f)
   {
      state_.cooldownRemaining = std::max(0.0f, state_.cooldownRemaining - deltaSeconds);
   }

   if (state_.reloading)
   {
      state_.reloadRemaining -= deltaSeconds;
      if (state_.reloadRemaining <= 0.0f)
      {
         state_.reloading = false;
         state_.reloadRemaining = 0.0f;
         state_.ammoInMag = GetSpec().magazineSize;
         return true;
      }
   }

   return false;
}

bool
Weapon::Update(float deltaSeconds, AmmoPool& ammoPool)
{
   if (deltaSeconds <= 0.0f)
   {
      return false;
   }

   if (state_.cooldownRemaining > 0.0f)
   {
      state_.cooldownRemaining = std::max(0.0f, state_.cooldownRemaining - deltaSeconds);
   }

   if (state_.reloading)
   {
      state_.reloadRemaining -= deltaSeconds;
      if (state_.reloadRemaining <= 0.0f)
      {
         state_.reloading = false;
         state_.reloadRemaining = 0.0f;
         const auto& spec = GetSpec();
         const int32_t needed = std::max(0, spec.magazineSize - state_.ammoInMag);
         const int32_t loaded = ammoPool.Consume(spec.ammoType, needed);
         state_.ammoInMag += loaded;
         return true;
      }
   }

   return false;
}

void
Weapon::Reset()
{
   const auto& spec = GetSpec();
   state_.ammoInMag = spec.magazineSize;
   state_.cooldownRemaining = 0.0f;
   state_.reloadRemaining = 0.0f;
   state_.reloading = false;
}

} // namespace looper
