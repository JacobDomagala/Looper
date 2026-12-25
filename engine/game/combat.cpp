#include "combat.hpp"
#include "enemy.hpp"
#include "level.hpp"
#include "player.hpp"
#include "renderer/texture.hpp"
#include "utils/file_manager.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <numbers>

namespace looper {
namespace {

constexpr float POOL_BASE_SPRITE_SIZE = 16.0f;
constexpr float BLOOD_IMPACT_BASE_SIZE = 96.0f;
constexpr float BLOOD_POOL_BASE_SIZE = 104.0f;
constexpr float ACTOR_HIT_RADIUS_FACTOR = 0.35f;
constexpr float MIN_ACTOR_HIT_RADIUS = 16.0f;
constexpr float MUZZLE_FLASH_DURATION_S = 0.065f;
constexpr float WALL_SPARK_DURATION_S = 0.085f;
constexpr float DEFAULT_BLOOD_IMPACT_FPS = 48.0f;
constexpr float DEFAULT_BLOOD_POOL_FPS = 8.0f;
constexpr float DEFAULT_PICKUP_SPIN_FPS = 24.0f;
constexpr float DROPPED_WEAPON_TOSS_DURATION_S = 0.24f;
constexpr float DROPPED_WEAPON_TOSS_DISTANCE = 26.0f;
constexpr float DROPPED_WEAPON_WALL_MARGIN = 18.0f;

float
ComputeActorHitRadius(const glm::ivec2& size)
{
   const auto minDim = static_cast< float >(std::min(size.x, size.y));
   return std::max(minDim * ACTOR_HIT_RADIUS_FACTOR, MIN_ACTOR_HIT_RADIUS);
}

void
ApplyOptionalMapsToSprite(renderer::Sprite& sprite, const SpriteAnimationSet& animSet)
{
   sprite.SetTextureFromFile(animSet.albedoTexture);
   if (!animSet.normalTexture.empty()
       && std::filesystem::exists(IMAGES_DIR / animSet.normalTexture))
   {
      if (const auto* normalTex = renderer::TextureLibrary::GetTexture(
             renderer::TextureType::NORMAL_MAP, animSet.normalTexture);
          normalTex != nullptr)
      {
         sprite.SetTextureID(renderer::TextureType::NORMAL_MAP, normalTex->GetID());
      }
   }
   if (!animSet.heightTexture.empty()
       && std::filesystem::exists(IMAGES_DIR / animSet.heightTexture))
   {
      if (const auto* heightTex = renderer::TextureLibrary::GetTexture(
             renderer::TextureType::HEIGHT_MAP, animSet.heightTexture);
          heightTex != nullptr)
      {
         sprite.SetTextureID(renderer::TextureType::HEIGHT_MAP, heightTex->GetID());
      }
   }
}

void
HideAndExtinguishSprite(renderer::Sprite& sprite)
{
   sprite.Hide();
   auto mat = sprite.GetLightingMaterial();
   mat.emissionStrength = 0.0f;
   sprite.SetLightingMaterial(mat);
}

} // namespace

SegmentCircleHit
IntersectSegmentCircle(const glm::vec2& start, const glm::vec2& end,
                       const glm::vec2& circleCenter, float radius)
{
   if (radius <= 0.0f)
   {
      return {};
   }

   const glm::vec2 d = end - start;
   const glm::vec2 f = start - circleCenter;
   const float radiusSq = radius * radius;
   const float c = glm::dot(f, f) - radiusSq;

   if (c <= 0.0f)
   {
      return {.hit = true, .t = 0.0f, .point = start};
   }

   const float a = glm::dot(d, d);
   if (a < 1e-8f)
   {
      return {};
   }

   const float b = glm::dot(f, d);
   const float discriminant = (b * b) - (a * c);
   if (discriminant < 0.0f)
   {
      return {};
   }

   const float t = (-b - std::sqrt(discriminant)) / a;
   if (t < 0.0f || t > 1.0f)
   {
      return {};
   }

   return {.hit = true, .t = t, .point = start + (d * t)};
}

glm::vec2
ApplySpreadToDirection(const glm::vec2& normalizedDir, float spreadOffsetRadians)
{
   const float len = glm::length(normalizedDir);
   const glm::vec2 base = len > 1e-6f ? (normalizedDir / len) : glm::vec2{1.0f, 0.0f};
   const float c = std::cos(spreadOffsetRadians);
   const float s = std::sin(spreadOffsetRadians);
   return glm::normalize(glm::vec2{(base.x * c) - (base.y * s), (base.x * s) + (base.y * c)});
}

glm::vec2
ComputeMuzzleWorldPosition(const glm::vec2& shooterCenter, const glm::vec2& aimDirection,
                           const glm::vec2& baseSpriteSize, const WeaponSpec& spec)
{
   const float len = glm::length(aimDirection);
   const glm::vec2 dir = len > 1e-6f ? (aimDirection / len) : glm::vec2{1.0f, 0.0f};
   const float baseWidth = std::max(baseSpriteSize.x, 16.0f);
   const float offset = baseWidth * spec.muzzleOffsetScale;
   return shooterCenter + (dir * offset);
}

bool
IsMechanicalCharacter(std::string_view characterName)
{
   const auto clean = StripWeaponOrStateSuffix(characterName);
   return clean == "RobotHound" || clean == "DeliveryDrone";
}

void
CombatSystem::Initialize(bool createSprites)
{
   Shutdown();

   initialized_ = true;
   hasSprites_ = createSprites;
   nextProjectileCursor_ = 0U;
   nextMuzzleLightCursor_ = 0U;
   nextImpactCursor_ = 0U;
   nextBloodPoolCursor_ = 0U;
   nextDroppedWeaponCursor_ = 0U;
   bloodVariantCounter_ = 0U;

   bloodBurstSet_ = SpriteAnimationLibrary::GetAnimationSet(BLOOD_ANIMATION_SHEET, "BloodBurst");
   bloodFanSet_ = SpriteAnimationLibrary::GetAnimationSet(BLOOD_ANIMATION_SHEET, "BloodFan");
   bloodSpraySet_ = SpriteAnimationLibrary::GetAnimationSet(BLOOD_ANIMATION_SHEET, "BloodSpray");
   bloodPoolSet_ = SpriteAnimationLibrary::GetAnimationSet(BLOOD_ANIMATION_SHEET, "BloodPool");
   kestrelPickupSet_ = SpriteAnimationLibrary::GetAnimationSet(PICKUP_ANIMATION_SHEET, "Kestrel");
   mastiffPickupSet_ = SpriteAnimationLibrary::GetAnimationSet(PICKUP_ANIMATION_SHEET, "Mastiff");

   projectiles_.resize(MAX_PROJECTILES);
   muzzleLights_.resize(MAX_MUZZLE_LIGHTS);
   impactEffects_.resize(MAX_IMPACT_EFFECTS);
   bloodPools_.resize(MAX_BLOOD_POOLS);
   droppedWeapons_.resize(MAX_DROPPED_WEAPONS);

   if (!hasSprites_)
   {
      return;
   }

   for (auto& slot : projectiles_)
   {
      slot.sprite.SetLightingMaterial({
         .emissionColor = glm::vec3(1.0f, 0.85f, 0.45f),
         .emissionStrength = 0.0f,
         .opacity = 0.0f,
         .receivesLight = false,
      });
      slot.sprite.SetSpriteTextured(glm::vec2(0.0f, 0.0f),
                                    glm::vec2(POOL_BASE_SPRITE_SIZE, POOL_BASE_SPRITE_SIZE),
                                    "white.png", 0U);
      HideAndExtinguishSprite(slot.sprite);
      slot.spriteVisible = false;
   }

   for (auto& slot : muzzleLights_)
   {
      slot.sprite.SetLightingMaterial({
         .emissionColor = glm::vec3(1.0f, 0.72f, 0.28f),
         .emissionStrength = 0.0f,
         .opacity = 0.0f,
         .receivesLight = false,
         .hideSprite = true,
         .coneAngle = 150.0f,
         .coneSoftness = 0.45f,
         .coneDirection = 0.0f,
         .lightElevation = 0.0f,
         .lightRadius = 280.0f,
         .ignoreHostOccluder = true,
      });
      slot.sprite.SetSpriteTextured(glm::vec2(0.0f, 0.0f), glm::vec2(24.0f, 24.0f), "white.png",
                                    0U);
      HideAndExtinguishSprite(slot.sprite);
      slot.spriteVisible = false;
   }

   for (auto& slot : impactEffects_)
   {
      slot.sprite.SetLightingMaterial({
         .emissionColor = glm::vec3(1.0f, 0.75f, 0.30f),
         .emissionStrength = 0.0f,
         .opacity = 0.0f,
         .receivesLight = true,
      });
      slot.sprite.SetSpriteTextured(glm::vec2(0.0f, 0.0f),
                                    glm::vec2(POOL_BASE_SPRITE_SIZE, POOL_BASE_SPRITE_SIZE),
                                    "white.png", 0U);
      HideAndExtinguishSprite(slot.sprite);
      slot.loadedVisualKey = static_cast< int8_t >(ImpactKind::SPARK);
      slot.spriteVisible = false;
   }

   for (auto& slot : bloodPools_)
   {
      slot.sprite.SetLightingMaterial({
         .emissionColor = glm::vec3(1.0f),
         .emissionStrength = 0.0f,
         .opacity = 0.0f,
         .receivesLight = true,
      });
      const std::string textureName =
         (bloodPoolSet_ != nullptr && !bloodPoolSet_->albedoTexture.empty())
            ? bloodPoolSet_->albedoTexture
            : std::string("white.png");
      slot.sprite.SetSpriteTextured(glm::vec2(0.0f, 0.0f),
                                    glm::vec2(BLOOD_POOL_BASE_SIZE, BLOOD_POOL_BASE_SIZE),
                                    textureName,
                                    static_cast< uint32_t >(BLOOD_POOL_RENDER_LAYER));
      if (bloodPoolSet_ != nullptr)
      {
         ApplyOptionalMapsToSprite(slot.sprite, *bloodPoolSet_);
      }
      HideAndExtinguishSprite(slot.sprite);
      slot.spriteVisible = false;
   }

   for (auto& slot : droppedWeapons_)
   {
      slot.sprite.SetLightingMaterial({
         .emissionColor = glm::vec3(1.0f),
         .emissionStrength = 0.0f,
         .opacity = 0.0f,
         .receivesLight = true,
      });
      const std::string textureName =
         (kestrelPickupSet_ != nullptr && !kestrelPickupSet_->albedoTexture.empty())
            ? kestrelPickupSet_->albedoTexture
            : std::string("white.png");
      slot.sprite.SetSpriteTextured(glm::vec2(0.0f, 0.0f),
                                    glm::vec2(POOL_BASE_SPRITE_SIZE, POOL_BASE_SPRITE_SIZE),
                                    textureName,
                                    static_cast< uint32_t >(DROPPED_LOOT_RENDER_LAYER));
      if (kestrelPickupSet_ != nullptr)
      {
         ApplyOptionalMapsToSprite(slot.sprite, *kestrelPickupSet_);
         slot.loadedWeaponType = WeaponType::KESTREL;
      }
      HideAndExtinguishSprite(slot.sprite);
      slot.spriteVisible = false;
   }
}

void
CombatSystem::Shutdown()
{
   projectiles_.clear();
   muzzleLights_.clear();
   impactEffects_.clear();
   bloodPools_.clear();
   droppedWeapons_.clear();
   frameEvents_.clear();
   initialized_ = false;
   hasSprites_ = false;
}

bool
CombatSystem::IsInitialized() const
{
   return initialized_;
}

void
CombatSystem::AddEventListener(EventListener listener)
{
   if (listener)
   {
      listeners_.push_back(std::move(listener));
   }
}

void
CombatSystem::ClearEventListeners()
{
   listeners_.clear();
}

void
CombatSystem::EmitEvent(const CombatEvent& event)
{
   frameEvents_.push_back(event);
   for (const auto& listener : listeners_)
   {
      listener(event);
   }
}

const std::vector< CombatEvent >&
CombatSystem::GetFrameEvents() const
{
   return frameEvents_;
}

void
CombatSystem::ClearFrameEvents()
{
   frameEvents_.clear();
}

void
CombatSystem::SpawnMuzzleLight(const glm::vec2& position, const glm::vec2& direction,
                               const WeaponSpec& spec)
{
   if (!initialized_ || muzzleLights_.empty() || spec.muzzleLightStrength <= 0.0f)
   {
      return;
   }

   auto* chosen = &muzzleLights_.at(nextMuzzleLightCursor_ % muzzleLights_.size());
   for (size_t i = 0; i < muzzleLights_.size(); ++i)
   {
      auto& candidate = muzzleLights_.at((nextMuzzleLightCursor_ + i) % muzzleLights_.size());
      if (!candidate.current.active)
      {
         chosen = &candidate;
         nextMuzzleLightCursor_ =
            static_cast< uint32_t >((nextMuzzleLightCursor_ + i + 1U) % muzzleLights_.size());
         break;
      }
   }

   chosen->current = {
      .active = true,
      .position = position,
      .angle = std::atan2(direction.y, direction.x),
      .remaining = MUZZLE_FLASH_DURATION_S,
      .duration = MUZZLE_FLASH_DURATION_S,
      .color = spec.muzzleLightColor,
      .peakStrength = spec.muzzleLightStrength,
      .radius = spec.muzzleLightRadius,
   };
   SyncMuzzleLightVisual(*chosen);
}

void
CombatSystem::SpawnBloodImpact(const glm::vec2& position, const glm::vec2& direction,
                               bool mechanical)
{
   if (!initialized_ || impactEffects_.empty())
   {
      return;
   }

   if (mechanical || (bloodBurstSet_ == nullptr && bloodFanSet_ == nullptr && bloodSpraySet_ == nullptr))
   {
      SpawnWallSpark(position, direction);
      return;
   }

   auto* chosen = &impactEffects_.at(nextImpactCursor_ % impactEffects_.size());
   for (size_t i = 0; i < impactEffects_.size(); ++i)
   {
      auto& candidate = impactEffects_.at((nextImpactCursor_ + i) % impactEffects_.size());
      if (!candidate.current.active)
      {
         chosen = &candidate;
         nextImpactCursor_ =
            static_cast< uint32_t >((nextImpactCursor_ + i + 1U) % impactEffects_.size());
         break;
      }
   }

   const uint32_t variant = bloodVariantCounter_++ % 3U;
   ImpactKind kind = ImpactKind::BLOOD_BURST;
   const SpriteAnimationSet* set = bloodBurstSet_;
   if (variant == 1U && bloodFanSet_ != nullptr)
   {
      kind = ImpactKind::BLOOD_FAN;
      set = bloodFanSet_;
   }
   else if (variant == 2U && bloodSpraySet_ != nullptr)
   {
      kind = ImpactKind::BLOOD_SPRAY;
      set = bloodSpraySet_;
   }

   float duration = 16.0f / DEFAULT_BLOOD_IMPACT_FPS;
   if (set != nullptr && !set->clips.empty() && set->clips.front().fps > 0.0f)
   {
      duration = static_cast< float >(set->clips.front().frameCount) / set->clips.front().fps;
   }

   chosen->current = {
      .active = true,
      .kind = kind,
      .position = position,
      .angle = std::atan2(direction.y, direction.x),
      .elapsed = 0.0f,
      .duration = duration,
      .scale = 1.0f,
   };
   SyncImpactVisual(*chosen);
}

void
CombatSystem::SpawnWallSpark(const glm::vec2& position, const glm::vec2& incomingDirection)
{
   if (!initialized_ || impactEffects_.empty())
   {
      return;
   }

   auto* chosen = &impactEffects_.at(nextImpactCursor_ % impactEffects_.size());
   for (size_t i = 0; i < impactEffects_.size(); ++i)
   {
      auto& candidate = impactEffects_.at((nextImpactCursor_ + i) % impactEffects_.size());
      if (!candidate.current.active)
      {
         chosen = &candidate;
         nextImpactCursor_ =
            static_cast< uint32_t >((nextImpactCursor_ + i + 1U) % impactEffects_.size());
         break;
      }
   }

   chosen->current = {
      .active = true,
      .kind = ImpactKind::SPARK,
      .position = position,
      .angle = std::atan2(-incomingDirection.y, -incomingDirection.x),
      .elapsed = 0.0f,
      .duration = WALL_SPARK_DURATION_S,
      .scale = 1.0f,
   };
   SyncImpactVisual(*chosen);
}

void
CombatSystem::SpawnBloodPool(const glm::vec2& position, bool mechanical)
{
   if (!initialized_ || bloodPools_.empty() || mechanical || bloodPoolSet_ == nullptr)
   {
      return;
   }

   auto* chosen = &bloodPools_.at(nextBloodPoolCursor_ % bloodPools_.size());
   nextBloodPoolCursor_ =
      static_cast< uint32_t >((nextBloodPoolCursor_ + 1U) % bloodPools_.size());

   const float angle = static_cast< float >(bloodVariantCounter_++ % 8U)
                       * (std::numbers::pi_v< float > * 0.25f);
   chosen->current = {
      .active = true,
      .position = position,
      .angle = angle,
      .elapsed = 0.0f,
      .scale = 1.0f,
   };
   SyncBloodPoolVisual(*chosen);
}

void
CombatSystem::SpawnDroppedWeapon(const Level& level, const glm::vec2& origin,
                                 const glm::vec2& impulseDirection, WeaponType weaponType,
                                 float characterBaseSize)
{
   if (!initialized_ || droppedWeapons_.empty() || weaponType == WeaponType::NONE)
   {
      return;
   }

   auto* chosen = &droppedWeapons_.at(nextDroppedWeaponCursor_ % droppedWeapons_.size());
   for (size_t i = 0; i < droppedWeapons_.size(); ++i)
   {
      auto& candidate =
         droppedWeapons_.at((nextDroppedWeaponCursor_ + i) % droppedWeapons_.size());
      if (!candidate.current.active)
      {
         chosen = &candidate;
         nextDroppedWeaponCursor_ =
            static_cast< uint32_t >((nextDroppedWeaponCursor_ + i + 1U) % droppedWeapons_.size());
         break;
      }
   }

   // Toss the dropped weapon slightly to the side of the falling body so it lands visibly nearby.
   const float sideSign = (bloodVariantCounter_++ % 2U == 0U) ? 1.0f : -1.0f;
   const glm::vec2 baseDir = glm::length(impulseDirection) > 1e-4f
                                ? glm::normalize(impulseDirection)
                                : glm::vec2{1.0f, 0.0f};
   const glm::vec2 tossDir = ApplySpreadToDirection(baseDir, sideSign * 0.45f);
   glm::vec2 targetPos = origin + (tossDir * DROPPED_WEAPON_TOSS_DISTANCE);

   glm::vec2 wallHitPos = {};
   float wallT = 1.0f;
   if (level.RaycastSolid(origin, targetPos, wallHitPos, wallT))
   {
      const float clearDist =
         std::max(0.0f, glm::length(wallHitPos - origin) - DROPPED_WEAPON_WALL_MARGIN);
      targetPos = origin + (tossDir * clearDist);
   }

   chosen->current = {
      .active = true,
      .weaponType = weaponType,
      .startPosition = origin,
      .targetPosition = targetPos,
      .position = origin,
      .elapsed = 0.0f,
      .tossDuration = DROPPED_WEAPON_TOSS_DURATION_S,
      .drawSize = ComputePickupDrawSize(weaponType, characterBaseSize),
   };
   SyncDroppedWeaponVisual(*chosen);

   EmitEvent({
      .type = CombatEventType::WEAPON_DROPPED,
      .position = origin,
      .direction = tossDir,
      .weaponType = weaponType,
      .sourceId = Object::INVALID_ID,
      .targetId = Object::INVALID_ID,
      .damage = 0,
   });
}

WeaponType
CombatSystem::FindNearbyDroppedWeapon(const glm::vec2& position, float pickupRadius) const
{
   if (!initialized_ || pickupRadius <= 0.0f)
   {
      return WeaponType::NONE;
   }

   const float radiusSq = pickupRadius * pickupRadius;
   float bestDistSq = radiusSq;
   WeaponType bestWeapon = WeaponType::NONE;

   for (const auto& slot : droppedWeapons_)
   {
      if (!slot.current.active || slot.current.elapsed < (slot.current.tossDuration * 0.5f))
      {
         continue;
      }

      const glm::vec2 delta = slot.current.position - position;
      const float distSq = glm::dot(delta, delta);
      if (distSq <= bestDistSq)
      {
         bestDistSq = distSq;
         bestWeapon = slot.current.weaponType;
      }
   }

   return bestWeapon;
}

bool
CombatSystem::TryPickupDroppedWeapon(const glm::vec2& position, float pickupRadius,
                                     WeaponType& outWeaponType)
{
   if (!initialized_ || pickupRadius <= 0.0f)
   {
      return false;
   }

   const float radiusSq = pickupRadius * pickupRadius;
   float bestDistSq = radiusSq;
   DroppedWeaponSlot* bestSlot = nullptr;

   for (auto& slot : droppedWeapons_)
   {
      if (!slot.current.active || slot.current.elapsed < (slot.current.tossDuration * 0.5f))
      {
         continue;
      }

      const glm::vec2 delta = slot.current.position - position;
      const float distSq = glm::dot(delta, delta);
      if (distSq <= bestDistSq)
      {
         bestDistSq = distSq;
         bestSlot = &slot;
      }
   }

   if (bestSlot == nullptr)
   {
      return false;
   }

   outWeaponType = bestSlot->current.weaponType;
   const glm::vec2 pickupPos = bestSlot->current.position;
   bestSlot->current.active = false;
   SyncDroppedWeaponVisual(*bestSlot);

   EmitEvent({
      .type = CombatEventType::WEAPON_PICKED_UP,
      .position = pickupPos,
      .direction = {1.0f, 0.0f},
      .weaponType = outWeaponType,
      .sourceId = Object::INVALID_ID,
      .targetId = Object::INVALID_ID,
      .damage = 0,
   });
   return true;
}

CombatSystem::SegmentHitResult
CombatSystem::SweepProjectileSegment(const Level& level, const glm::vec2& start,
                                     const glm::vec2& end, ObjectType ownerType) const
{
   SegmentHitResult result;

   glm::vec2 wallPoint = {};
   float wallT = 1.0f;
   if (level.RaycastSolid(start, end, wallPoint, wallT))
   {
      result.hitWall = true;
      result.t = wallT;
      result.point = wallPoint;
   }

   if (ownerType == ObjectType::PLAYER)
   {
      const auto& enemies = level.GetEnemies();
      for (size_t i = 0; i < enemies.size(); ++i)
      {
         const auto& enemy = enemies.at(i);
         if (!enemy.IsAlive())
         {
            continue;
         }

         const float radius = ComputeActorHitRadius(enemy.GetSize());
         const auto hit = IntersectSegmentCircle(start, end, enemy.GetCenteredPosition(), radius);
         if (hit.hit && hit.t <= result.t)
         {
            result.hitActor = true;
            result.hitWall = false;
            result.hitPlayer = false;
            result.enemyIndex = i;
            result.t = hit.t;
            result.point = hit.point;
         }
      }
   }
   else if (ownerType == ObjectType::ENEMY)
   {
      const auto& player = level.GetPlayer();
      if (player.IsAlive())
      {
         const float radius = ComputeActorHitRadius(player.GetSize());
         const auto hit = IntersectSegmentCircle(start, end, player.GetCenteredPosition(), radius);
         if (hit.hit && hit.t <= result.t)
         {
            result.hitActor = true;
            result.hitWall = false;
            result.hitPlayer = true;
            result.t = hit.t;
            result.point = hit.point;
         }
      }
   }

   return result;
}

void
CombatSystem::ResolveSegmentHit(Level& level, const SegmentHitResult& hit, const glm::vec2& origin,
                                const glm::vec2& direction, int32_t damage, WeaponType weaponType,
                                Object::ID ownerId)
{
   if (hit.hitActor)
   {
      if (hit.hitPlayer)
      {
         auto& player = level.GetPlayer();
         const bool wasAlive = player.IsAlive();
         player.Hit(damage);

         const bool mechanical = IsMechanicalCharacter(player.GetSpriteAnimationConfig().character);
         SpawnBloodImpact(hit.point, direction, mechanical);
         EmitEvent({
            .type = CombatEventType::HIT_ACTOR,
            .position = hit.point,
            .direction = direction,
            .weaponType = weaponType,
            .sourceId = ownerId,
            .targetId = player.GetID(),
            .damage = damage,
         });

         if (wasAlive && !player.IsAlive())
         {
            const auto restingPos = player.GetFallenRestingPosition();
            SpawnBloodPool(restingPos, mechanical);
            SpawnDroppedWeapon(level, restingPos, direction, player.GetCurrentWeaponType(),
                               static_cast< float >(player.GetSize().x));
            EmitEvent({
               .type = CombatEventType::ACTOR_DIED,
               .position = player.GetCenteredPosition(),
               .direction = direction,
               .weaponType = weaponType,
               .sourceId = ownerId,
               .targetId = player.GetID(),
               .damage = damage,
            });
         }
      }
      else if (hit.enemyIndex < level.GetEnemies().size())
      {
         auto& enemy = level.GetEnemies().at(hit.enemyIndex);
         const bool wasAlive = enemy.IsAlive();
         enemy.Hit(damage);
         if (enemy.IsAlive())
         {
            enemy.AlertToPosition(origin);
         }

         const bool mechanical = IsMechanicalCharacter(enemy.GetSpriteAnimationConfig().character);
         SpawnBloodImpact(hit.point, direction, mechanical);
         EmitEvent({
            .type = CombatEventType::HIT_ACTOR,
            .position = hit.point,
            .direction = direction,
            .weaponType = weaponType,
            .sourceId = ownerId,
            .targetId = enemy.GetID(),
            .damage = damage,
         });

         if (wasAlive && !enemy.IsAlive())
         {
            const auto restingPos = enemy.GetFallenRestingPosition();
            SpawnBloodPool(restingPos, mechanical);
            SpawnDroppedWeapon(level, restingPos, direction, enemy.GetWeaponType(),
                               static_cast< float >(enemy.GetSize().x));
            EmitEvent({
               .type = CombatEventType::ACTOR_DIED,
               .position = enemy.GetCenteredPosition(),
               .direction = direction,
               .weaponType = weaponType,
               .sourceId = ownerId,
               .targetId = enemy.GetID(),
               .damage = damage,
            });
         }
      }
   }
   else if (hit.hitWall)
   {
      SpawnWallSpark(hit.point, direction);
      EmitEvent({
         .type = CombatEventType::HIT_WALL,
         .position = hit.point,
         .direction = direction,
         .weaponType = weaponType,
         .sourceId = ownerId,
         .targetId = Object::INVALID_ID,
         .damage = 0,
      });
   }
}

void
CombatSystem::SpawnProjectile(Level& level, const ProjectileSpawnParams& params)
{
   if (!initialized_ || projectiles_.empty())
   {
      return;
   }

   const auto& spec = GetWeaponSpec(params.weaponType);
   const float dirLen = glm::length(params.direction);
   const glm::vec2 dir = dirLen > 1e-6f ? (params.direction / dirLen) : glm::vec2{1.0f, 0.0f};
   const float speed = params.speedOverride > 0.0f ? params.speedOverride : spec.projectileSpeed;
   const float range = params.rangeOverride > 0.0f ? params.rangeOverride : spec.range;
   const int32_t damage = params.damageOverride > 0 ? params.damageOverride : spec.damage;

   EmitEvent({
      .type = CombatEventType::SHOT_FIRED,
      .position = params.muzzlePosition,
      .direction = dir,
      .weaponType = params.weaponType,
      .sourceId = params.ownerId,
      .targetId = Object::INVALID_ID,
      .damage = damage,
   });

   // Prevent shooting through thin walls or missing point-blank targets between body and muzzle.
   const auto barrelHit =
      SweepProjectileSegment(level, params.shooterCenter, params.muzzlePosition, params.ownerType);
   if (barrelHit.hitWall || barrelHit.hitActor)
   {
      SpawnMuzzleLight(barrelHit.point, dir, spec);
      ResolveSegmentHit(level, barrelHit, params.shooterCenter, dir, damage, params.weaponType,
                        params.ownerId);
      return;
   }

   SpawnMuzzleLight(params.muzzlePosition, dir, spec);

   auto* chosen = &projectiles_.at(nextProjectileCursor_ % projectiles_.size());
   for (size_t i = 0; i < projectiles_.size(); ++i)
   {
      auto& candidate = projectiles_.at((nextProjectileCursor_ + i) % projectiles_.size());
      if (!candidate.current.active)
      {
         chosen = &candidate;
         nextProjectileCursor_ =
            static_cast< uint32_t >((nextProjectileCursor_ + i + 1U) % projectiles_.size());
         break;
      }
   }

   chosen->current = {
      .active = true,
      .position = params.muzzlePosition,
      .origin = params.shooterCenter,
      .direction = dir,
      .speed = speed,
      .remainingRange = range,
      .traveledDistance = 0.0f,
      .damage = damage,
      .ownerId = params.ownerId,
      .ownerType = params.ownerType,
      .weaponType = params.weaponType,
   };
   SyncProjectileVisual(*chosen);
}

void
CombatSystem::Update(Level& level, time::milliseconds deltaTime, bool isReverse)
{
   if (!initialized_)
   {
      return;
   }

   if (isReverse)
   {
      for (auto& slot : projectiles_)
      {
         if (slot.history.GetNumFrames() > 0)
         {
            slot.current = slot.history.GetLastState();
            SyncProjectileVisual(slot);
         }
      }
      for (auto& slot : muzzleLights_)
      {
         if (slot.history.GetNumFrames() > 0)
         {
            slot.current = slot.history.GetLastState();
            SyncMuzzleLightVisual(slot);
         }
      }
      for (auto& slot : impactEffects_)
      {
         if (slot.history.GetNumFrames() > 0)
         {
            slot.current = slot.history.GetLastState();
            SyncImpactVisual(slot);
         }
      }
      for (auto& slot : bloodPools_)
      {
         if (slot.history.GetNumFrames() > 0)
         {
            slot.current = slot.history.GetLastState();
            SyncBloodPoolVisual(slot);
         }
      }
      for (auto& slot : droppedWeapons_)
      {
         if (slot.history.GetNumFrames() > 0)
         {
            slot.current = slot.history.GetLastState();
            SyncDroppedWeaponVisual(slot);
         }
      }
      return;
   }

   const float dtSeconds = static_cast< float >(deltaTime.count()) / 1000.0f;

   for (auto& slot : projectiles_)
   {
      slot.history.PushState(slot.current);
      if (!slot.current.active)
      {
         continue;
      }

      const float stepDist = std::min(slot.current.speed * dtSeconds, slot.current.remainingRange);
      if (stepDist <= 0.0f)
      {
         slot.current.active = false;
         SyncProjectileVisual(slot);
         continue;
      }

      const glm::vec2 prevPos = slot.current.position;
      const glm::vec2 nextPos = prevPos + (slot.current.direction * stepDist);

      const auto hit = SweepProjectileSegment(level, prevPos, nextPos, slot.current.ownerType);
      if (hit.hitWall || hit.hitActor)
      {
         ResolveSegmentHit(level, hit, slot.current.origin, slot.current.direction,
                           slot.current.damage, slot.current.weaponType, slot.current.ownerId);
         slot.current.active = false;
         SyncProjectileVisual(slot);
         continue;
      }

      slot.current.position = nextPos;
      slot.current.traveledDistance += stepDist;
      slot.current.remainingRange -= stepDist;
      if (slot.current.remainingRange <= 0.0f || !level.IsInLevelBoundaries(nextPos))
      {
         slot.current.active = false;
      }

      SyncProjectileVisual(slot);
   }

   for (auto& slot : muzzleLights_)
   {
      slot.history.PushState(slot.current);
      if (!slot.current.active)
      {
         continue;
      }

      slot.current.remaining -= dtSeconds;
      if (slot.current.remaining <= 0.0f)
      {
         slot.current.active = false;
         slot.current.remaining = 0.0f;
      }
      SyncMuzzleLightVisual(slot);
   }

   for (auto& slot : impactEffects_)
   {
      slot.history.PushState(slot.current);
      if (!slot.current.active)
      {
         continue;
      }

      slot.current.elapsed += dtSeconds;
      if (slot.current.elapsed >= slot.current.duration)
      {
         slot.current.active = false;
      }
      SyncImpactVisual(slot);
   }

   for (auto& slot : bloodPools_)
   {
      slot.history.PushState(slot.current);
      if (!slot.current.active)
      {
         continue;
      }

      slot.current.elapsed += dtSeconds;
      SyncBloodPoolVisual(slot);
   }

   for (auto& slot : droppedWeapons_)
   {
      slot.history.PushState(slot.current);
      if (!slot.current.active)
      {
         continue;
      }

      slot.current.elapsed += dtSeconds;
      if (slot.current.tossDuration > 1e-4f && slot.current.elapsed < slot.current.tossDuration)
      {
         const float rawT = std::clamp(slot.current.elapsed / slot.current.tossDuration, 0.0f, 1.0f);
         const float easedT = 1.0f - ((1.0f - rawT) * (1.0f - rawT));
         slot.current.position = glm::mix(slot.current.startPosition, slot.current.targetPosition, easedT);
      }
      else
      {
         slot.current.position = slot.current.targetPosition;
      }
      SyncDroppedWeaponVisual(slot);
   }
}

void
CombatSystem::Render()
{
   if (!initialized_ || !hasSprites_)
   {
      return;
   }

   for (auto& slot : bloodPools_)
   {
      slot.sprite.Render();
   }
   for (auto& slot : droppedWeapons_)
   {
      slot.sprite.Render();
   }
   for (auto& slot : impactEffects_)
   {
      slot.sprite.Render();
   }
   for (auto& slot : muzzleLights_)
   {
      slot.sprite.Render();
   }
   for (auto& slot : projectiles_)
   {
      slot.sprite.Render();
   }
}

size_t
CombatSystem::GetActiveProjectileCount() const
{
   return static_cast< size_t >(std::ranges::count_if(
      projectiles_, [](const ProjectileSlot& slot) { return slot.current.active; }));
}

size_t
CombatSystem::GetActiveMuzzleLightCount() const
{
   return static_cast< size_t >(std::ranges::count_if(
      muzzleLights_, [](const MuzzleLightSlot& slot) { return slot.current.active; }));
}

size_t
CombatSystem::GetActiveImpactEffectCount() const
{
   return static_cast< size_t >(std::ranges::count_if(
      impactEffects_, [](const ImpactEffectSlot& slot) { return slot.current.active; }));
}

size_t
CombatSystem::GetActiveBloodPoolCount() const
{
   return static_cast< size_t >(std::ranges::count_if(
      bloodPools_, [](const BloodPoolSlot& slot) { return slot.current.active; }));
}

size_t
CombatSystem::GetActiveDroppedWeaponCount() const
{
   return static_cast< size_t >(std::ranges::count_if(
      droppedWeapons_, [](const DroppedWeaponSlot& slot) { return slot.current.active; }));
}

void
CombatSystem::SyncProjectileVisual(ProjectileSlot& slot) const
{
   if (!hasSprites_)
   {
      return;
   }

   if (!slot.current.active)
   {
      if (slot.spriteVisible)
      {
         HideAndExtinguishSprite(slot.sprite);
         slot.spriteVisible = false;
      }
      return;
   }

   const auto& spec = GetWeaponSpec(slot.current.weaponType);
   const float tracerLength =
      std::clamp(slot.current.traveledDistance, 10.0f, std::max(spec.tracerSize.x, 10.0f));
   const float tracerThickness = std::max(spec.tracerSize.y, 2.0f);
   const glm::vec2 centerPos =
      slot.current.position - (slot.current.direction * (tracerLength * 0.5f));

   slot.sprite.SetInitialPosition(centerPos);
   slot.sprite.Rotate(std::atan2(slot.current.direction.y, slot.current.direction.x));
   slot.sprite.SetModifiers({
      .scale = {tracerLength / POOL_BASE_SPRITE_SIZE, tracerThickness / POOL_BASE_SPRITE_SIZE},
   });
   slot.sprite.SetColor(spec.tracerColor);
   slot.sprite.SetLightingMaterial({
      .emissionColor = glm::vec3(spec.tracerColor.r, spec.tracerColor.g, spec.tracerColor.b),
      .emissionStrength = 2.4f,
      .opacity = 0.0f,
      .receivesLight = false,
   });
   slot.spriteVisible = true;
}

void
CombatSystem::SyncMuzzleLightVisual(MuzzleLightSlot& slot) const
{
   if (!hasSprites_)
   {
      return;
   }

   if (!slot.current.active || slot.current.duration <= 0.0f)
   {
      if (slot.spriteVisible)
      {
         HideAndExtinguishSprite(slot.sprite);
         slot.spriteVisible = false;
      }
      return;
   }

   const float frac = std::clamp(slot.current.remaining / slot.current.duration, 0.0f, 1.0f);
   const float intensity = frac * frac;

   slot.sprite.SetInitialPosition(slot.current.position);
   slot.sprite.Rotate(slot.current.angle);
   slot.sprite.SetColor({1.0f, 1.0f, 1.0f, 1.0f});
   slot.sprite.SetLightingMaterial({
      .emissionColor = slot.current.color,
      .emissionStrength = slot.current.peakStrength * intensity,
      .opacity = 0.0f,
      .receivesLight = false,
      .hideSprite = true,
      .coneAngle = 150.0f,
      .coneSoftness = 0.45f,
      .coneDirection = 0.0f,
      .lightElevation = 0.0f,
      .lightRadius = slot.current.radius,
      .ignoreHostOccluder = true,
   });
   slot.spriteVisible = true;
}

void
CombatSystem::SyncImpactVisual(ImpactEffectSlot& slot) const
{
   if (!hasSprites_)
   {
      return;
   }

   if (!slot.current.active)
   {
      if (slot.spriteVisible)
      {
         HideAndExtinguishSprite(slot.sprite);
         slot.spriteVisible = false;
      }
      return;
   }

   const auto visualKey = static_cast< int8_t >(slot.current.kind);

   if (slot.current.kind == ImpactKind::SPARK)
   {
      if (slot.loadedVisualKey != visualKey)
      {
         slot.sprite.SetTextureFromFile("white.png");
         slot.sprite.SetSheetFrame({});
         slot.loadedVisualKey = visualKey;
      }

      const float frac =
         slot.current.duration > 0.0f
            ? std::clamp(1.0f - (slot.current.elapsed / slot.current.duration), 0.0f, 1.0f)
            : 0.0f;
      const float length = glm::mix(6.0f, 22.0f, frac) * slot.current.scale;
      const float width = glm::mix(2.5f, 7.5f, frac) * slot.current.scale;

      slot.sprite.SetInitialPosition(slot.current.position);
      slot.sprite.Rotate(slot.current.angle);
      slot.sprite.SetModifiers({
         .scale = {length / POOL_BASE_SPRITE_SIZE, width / POOL_BASE_SPRITE_SIZE},
      });
      slot.sprite.SetColor({1.0f, 0.84f, 0.40f, frac});
      slot.sprite.SetLightingMaterial({
         .emissionColor = glm::vec3(1.0f, 0.68f, 0.22f),
         .emissionStrength = 3.5f * frac,
         .opacity = 0.0f,
         .receivesLight = false,
      });
      slot.spriteVisible = true;
      return;
   }

   const SpriteAnimationSet* set = bloodBurstSet_;
   if (slot.current.kind == ImpactKind::BLOOD_FAN && bloodFanSet_ != nullptr)
   {
      set = bloodFanSet_;
   }
   else if (slot.current.kind == ImpactKind::BLOOD_SPRAY && bloodSpraySet_ != nullptr)
   {
      set = bloodSpraySet_;
   }

   if (set == nullptr || set->clips.empty())
   {
      return;
   }

   if (slot.loadedVisualKey != visualKey)
   {
      ApplyOptionalMapsToSprite(slot.sprite, *set);
      slot.loadedVisualKey = visualKey;
   }

   const auto& clip = set->clips.front();
   const float fps = clip.fps > 0.0f ? clip.fps : DEFAULT_BLOOD_IMPACT_FPS;
   const uint32_t frameOffset = std::min(
      static_cast< uint32_t >(std::floor(std::max(0.0f, slot.current.elapsed) * fps)),
      clip.frameCount > 0U ? (clip.frameCount - 1U) : 0U);

   const float drawSize = BLOOD_IMPACT_BASE_SIZE * set->sizeMultiplier * slot.current.scale;
   slot.sprite.SetInitialPosition(slot.current.position);
   slot.sprite.Rotate(slot.current.angle);
   slot.sprite.SetModifiers({
      .scale = {drawSize / POOL_BASE_SPRITE_SIZE, drawSize / POOL_BASE_SPRITE_SIZE},
   });
   slot.sprite.SetColor({1.0f, 1.0f, 1.0f, 1.0f});
   slot.sprite.SetLightingMaterial({
      .emissionColor = glm::vec3(1.0f),
      .emissionStrength = 0.0f,
      .opacity = 0.0f,
      .receivesLight = true,
   });
   slot.sprite.SetSheetFrame({
      .columns = set->columns,
      .rows = set->rows,
      .frameIndex = clip.startFrame + frameOffset,
   });
   slot.spriteVisible = true;
}

void
CombatSystem::SyncBloodPoolVisual(BloodPoolSlot& slot) const
{
   if (!hasSprites_ || bloodPoolSet_ == nullptr || bloodPoolSet_->clips.empty())
   {
      return;
   }

   if (!slot.current.active)
   {
      if (slot.spriteVisible)
      {
         HideAndExtinguishSprite(slot.sprite);
         slot.spriteVisible = false;
      }
      return;
   }

   const auto& clip = bloodPoolSet_->clips.front();
   const float fps = clip.fps > 0.0f ? clip.fps : DEFAULT_BLOOD_POOL_FPS;
   const uint32_t frameOffset = std::min(
      static_cast< uint32_t >(std::floor(std::max(0.0f, slot.current.elapsed) * fps)),
      clip.frameCount > 0U ? (clip.frameCount - 1U) : 0U);

   slot.sprite.SetInitialPosition(slot.current.position);
   slot.sprite.Rotate(slot.current.angle);
   slot.sprite.SetModifiers({.scale = {slot.current.scale, slot.current.scale}});
   slot.sprite.SetColor({1.0f, 1.0f, 1.0f, 0.92f});
   slot.sprite.SetLightingMaterial({
      .emissionColor = glm::vec3(1.0f),
      .emissionStrength = 0.0f,
      .opacity = 0.0f,
      .receivesLight = true,
   });
   slot.sprite.SetSheetFrame({
      .columns = bloodPoolSet_->columns,
      .rows = bloodPoolSet_->rows,
      .frameIndex = clip.startFrame + frameOffset,
   });
   slot.spriteVisible = true;
}

void
CombatSystem::SyncDroppedWeaponVisual(DroppedWeaponSlot& slot) const
{
   if (!hasSprites_)
   {
      return;
   }

   if (!slot.current.active)
   {
      if (slot.spriteVisible)
      {
         HideAndExtinguishSprite(slot.sprite);
         slot.spriteVisible = false;
      }
      return;
   }

   const SpriteAnimationSet* set = (slot.current.weaponType == WeaponType::MASTIFF)
                                      ? mastiffPickupSet_
                                      : kestrelPickupSet_;
   if (set == nullptr || set->clips.empty())
   {
      return;
   }

   if (slot.loadedWeaponType != slot.current.weaponType)
   {
      ApplyOptionalMapsToSprite(slot.sprite, *set);
      slot.loadedWeaponType = slot.current.weaponType;
   }

   const auto& clip = set->clips.front();
   const float fps = clip.fps > 0.0f ? clip.fps : DEFAULT_PICKUP_SPIN_FPS;
   const uint32_t frameCount = std::max(clip.frameCount, 1U);
   const uint32_t frameOffset =
      static_cast< uint32_t >(std::floor(std::max(0.0f, slot.current.elapsed) * fps)) % frameCount;

   const float drawSize = std::max(slot.current.drawSize, 16.0f);
   const glm::vec3 accentGlow = (slot.current.weaponType == WeaponType::MASTIFF)
                                   ? glm::vec3(1.0f, 0.42f, 0.25f)
                                   : glm::vec3(0.30f, 0.90f, 0.95f);

   slot.sprite.SetInitialPosition(slot.current.position);
   slot.sprite.Rotate(0.0f);
   slot.sprite.SetModifiers({
      .scale = {drawSize / POOL_BASE_SPRITE_SIZE, drawSize / POOL_BASE_SPRITE_SIZE},
   });
   slot.sprite.SetColor({1.0f, 1.0f, 1.0f, 1.0f});
   slot.sprite.SetLightingMaterial({
      .emissionColor = accentGlow,
      .emissionStrength = 0.28f,
      .opacity = 0.0f,
      .receivesLight = true,
   });
   slot.sprite.SetSheetFrame({
      .columns = set->columns,
      .rows = set->rows,
      .frameIndex = clip.startFrame + frameOffset,
   });
   slot.spriteVisible = true;
}

} // namespace looper
