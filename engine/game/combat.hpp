#pragma once

#include "object.hpp"
#include "renderer/sprite.hpp"
#include "sprite_animation.hpp"
#include "state_list.hpp"
#include "utils/time/time_step.hpp"
#include "weapon.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

namespace looper {

class Level;

struct SegmentCircleHit
{
   bool hit = false;
   float t = 1.0f;
   glm::vec2 point = {};
};

[[nodiscard]] SegmentCircleHit
IntersectSegmentCircle(const glm::vec2& start, const glm::vec2& end,
                       const glm::vec2& circleCenter, float radius);

[[nodiscard]] glm::vec2
ApplySpreadToDirection(const glm::vec2& normalizedDir, float spreadOffsetRadians);

[[nodiscard]] glm::vec2
ComputeMuzzleWorldPosition(const glm::vec2& shooterCenter, const glm::vec2& aimDirection,
                           const glm::vec2& baseSpriteSize, const WeaponSpec& spec);

[[nodiscard]] bool
IsMechanicalCharacter(std::string_view characterName);

enum class CombatEventType : uint8_t
{
   SHOT_FIRED = 0,
   DRY_FIRE,
   RELOAD_STARTED,
   RELOAD_FINISHED,
   WEAPON_SWITCHED,
   HIT_ACTOR,
   HIT_WALL,
   ACTOR_DIED,
   WEAPON_DROPPED,
   WEAPON_PICKED_UP
};

struct CombatEvent
{
   CombatEventType type = CombatEventType::SHOT_FIRED;
   glm::vec2 position = {};
   glm::vec2 direction = {1.0f, 0.0f};
   WeaponType weaponType = WeaponType::NONE;
   Object::ID sourceId = Object::INVALID_ID;
   Object::ID targetId = Object::INVALID_ID;
   int32_t damage = 0;
};

struct ProjectileSpawnParams
{
   glm::vec2 shooterCenter = {};
   glm::vec2 muzzlePosition = {};
   glm::vec2 direction = {1.0f, 0.0f};
   WeaponType weaponType = WeaponType::KESTREL;
   Object::ID ownerId = Object::INVALID_ID;
   ObjectType ownerType = ObjectType::PLAYER;
   float speedOverride = 0.0f;
   float rangeOverride = 0.0f;
   int32_t damageOverride = 0;
};

class CombatSystem
{
 public:
   using EventListener = std::function< void(const CombatEvent&) >;

   static constexpr size_t MAX_PROJECTILES = 64U;
   static constexpr size_t MAX_MUZZLE_LIGHTS = 16U;
   static constexpr size_t MAX_IMPACT_EFFECTS = 32U;
   static constexpr size_t MAX_BLOOD_POOLS = 24U;
   static constexpr size_t MAX_DROPPED_WEAPONS = 24U;

   void
   Initialize(bool createSprites);

   void
   Shutdown();

   [[nodiscard]] bool
   IsInitialized() const;

   void
   AddEventListener(EventListener listener);

   void
   ClearEventListeners();

   void
   EmitEvent(const CombatEvent& event);

   [[nodiscard]] const std::vector< CombatEvent >&
   GetFrameEvents() const;

   void
   ClearFrameEvents();

   void
   SpawnProjectile(Level& level, const ProjectileSpawnParams& params);

   void
   SpawnMuzzleLight(const glm::vec2& position, const glm::vec2& direction,
                    const WeaponSpec& spec);

   void
   SpawnBloodImpact(const glm::vec2& position, const glm::vec2& direction, bool mechanical = false);

   void
   SpawnWallSpark(const glm::vec2& position, const glm::vec2& incomingDirection);

   void
   SpawnBloodPool(const glm::vec2& position, bool mechanical = false);

   void
   SpawnDroppedWeapon(const Level& level, const glm::vec2& origin,
                      const glm::vec2& impulseDirection, WeaponType weaponType,
                      float characterBaseSize = 120.0f);

   [[nodiscard]] WeaponType
   FindNearbyDroppedWeapon(const glm::vec2& position, float pickupRadius) const;

   bool
   TryPickupDroppedWeapon(const glm::vec2& position, float pickupRadius, WeaponType& outWeaponType);

   void
   Update(Level& level, time::milliseconds deltaTime, bool isReverse);

   void
   Render();

   [[nodiscard]] size_t
   GetActiveProjectileCount() const;

   [[nodiscard]] size_t
   GetActiveMuzzleLightCount() const;

   [[nodiscard]] size_t
   GetActiveImpactEffectCount() const;

   [[nodiscard]] size_t
   GetActiveBloodPoolCount() const;

   [[nodiscard]] size_t
   GetActiveDroppedWeaponCount() const;

 private:
   enum class ImpactKind : uint8_t
   {
      SPARK = 0,
      BLOOD_BURST = 1,
      BLOOD_FAN = 2,
      BLOOD_SPRAY = 3
   };

   struct ProjectileState
   {
      bool active = false;
      glm::vec2 position = {};
      glm::vec2 origin = {};
      glm::vec2 direction = {1.0f, 0.0f};
      float speed = 2200.0f;
      float remainingRange = 0.0f;
      float traveledDistance = 0.0f;
      int32_t damage = 0;
      Object::ID ownerId = Object::INVALID_ID;
      ObjectType ownerType = ObjectType::NONE;
      WeaponType weaponType = WeaponType::KESTREL;
   };

   struct ProjectileSlot
   {
      ProjectileState current = {};
      StateList< ProjectileState > history = {};
      renderer::Sprite sprite = {};
      bool spriteVisible = false;
   };

   struct MuzzleLightState
   {
      bool active = false;
      glm::vec2 position = {};
      float angle = 0.0f;
      float remaining = 0.0f;
      float duration = 0.065f;
      glm::vec3 color = {1.0f, 0.72f, 0.28f};
      float peakStrength = 4.5f;
      float radius = 280.0f;
   };

   struct MuzzleLightSlot
   {
      MuzzleLightState current = {};
      StateList< MuzzleLightState > history = {};
      renderer::Sprite sprite = {};
      bool spriteVisible = false;
   };

   struct ImpactEffectState
   {
      bool active = false;
      ImpactKind kind = ImpactKind::SPARK;
      glm::vec2 position = {};
      float angle = 0.0f;
      float elapsed = 0.0f;
      float duration = 0.08f;
      float scale = 1.0f;
   };

   struct ImpactEffectSlot
   {
      ImpactEffectState current = {};
      StateList< ImpactEffectState > history = {};
      renderer::Sprite sprite = {};
      int8_t loadedVisualKey = -1;
      bool spriteVisible = false;
   };

   struct BloodPoolState
   {
      bool active = false;
      glm::vec2 position = {};
      float angle = 0.0f;
      float elapsed = 0.0f;
      float scale = 1.0f;
   };

   struct BloodPoolSlot
   {
      BloodPoolState current = {};
      StateList< BloodPoolState > history = {};
      renderer::Sprite sprite = {};
      bool spriteVisible = false;
   };

   struct DroppedWeaponState
   {
      bool active = false;
      WeaponType weaponType = WeaponType::NONE;
      glm::vec2 startPosition = {};
      glm::vec2 targetPosition = {};
      glm::vec2 position = {};
      float elapsed = 0.0f;
      float tossDuration = 0.26f;
      float drawSize = 58.0f;
   };

   struct DroppedWeaponSlot
   {
      DroppedWeaponState current = {};
      StateList< DroppedWeaponState > history = {};
      renderer::Sprite sprite = {};
      WeaponType loadedWeaponType = WeaponType::NONE;
      bool spriteVisible = false;
   };

   struct SegmentHitResult
   {
      bool hitWall = false;
      bool hitActor = false;
      bool hitPlayer = false;
      size_t enemyIndex = 0U;
      float t = 1.0f;
      glm::vec2 point = {};
   };

   [[nodiscard]] SegmentHitResult
   SweepProjectileSegment(const Level& level, const glm::vec2& start, const glm::vec2& end,
                          ObjectType ownerType) const;

   void
   ResolveSegmentHit(Level& level, const SegmentHitResult& hit, const glm::vec2& origin,
                     const glm::vec2& direction, int32_t damage, WeaponType weaponType,
                     Object::ID ownerId);

   void
   SyncProjectileVisual(ProjectileSlot& slot) const;

   void
   SyncMuzzleLightVisual(MuzzleLightSlot& slot) const;

   void
   SyncImpactVisual(ImpactEffectSlot& slot) const;

   void
   SyncBloodPoolVisual(BloodPoolSlot& slot) const;

   void
   SyncDroppedWeaponVisual(DroppedWeaponSlot& slot) const;

   bool initialized_ = false;
   bool hasSprites_ = false;
   uint32_t nextProjectileCursor_ = 0U;
   uint32_t nextMuzzleLightCursor_ = 0U;
   uint32_t nextImpactCursor_ = 0U;
   uint32_t nextBloodPoolCursor_ = 0U;
   uint32_t nextDroppedWeaponCursor_ = 0U;
   uint32_t bloodVariantCounter_ = 0U;

   const SpriteAnimationSet* bloodBurstSet_ = nullptr;
   const SpriteAnimationSet* bloodFanSet_ = nullptr;
   const SpriteAnimationSet* bloodSpraySet_ = nullptr;
   const SpriteAnimationSet* bloodPoolSet_ = nullptr;
   const SpriteAnimationSet* kestrelPickupSet_ = nullptr;
   const SpriteAnimationSet* mastiffPickupSet_ = nullptr;

   std::vector< ProjectileSlot > projectiles_;
   std::vector< MuzzleLightSlot > muzzleLights_;
   std::vector< ImpactEffectSlot > impactEffects_;
   std::vector< BloodPoolSlot > bloodPools_;
   std::vector< DroppedWeaponSlot > droppedWeapons_;

   std::vector< EventListener > listeners_;
   std::vector< CombatEvent > frameEvents_;
};

} // namespace looper
