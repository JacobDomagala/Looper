#include "game/combat.hpp"
#include "game/enemy.hpp"
#include "game/game.hpp"
#include "game/game_hud.hpp"
#include "game/level.hpp"
#include "game/player.hpp"
#include "game/sprite_animation.hpp"
#include "game/weapon.hpp"
#include "renderer/camera/camera.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

using namespace looper;

namespace {

void
Require(bool condition, const char* message)
{
   if (!condition)
   {
      throw std::runtime_error(message);
   }
}

void
TestWeaponSpecsAndLifecycle()
{
   const auto& kestrelSpec = GetWeaponSpec(WeaponType::KESTREL);
   const auto& mastiffSpec = GetWeaponSpec(WeaponType::MASTIFF);

   Require(kestrelSpec.name == "Kestrel", "Kestrel name must be Kestrel");
   Require(kestrelSpec.fireMode == FireMode::SEMI_AUTO, "Kestrel must be semi-auto");
   Require(kestrelSpec.magazineSize == 12, "Kestrel magazine must hold 12 rounds");
   Require(std::abs(kestrelSpec.fireInterval - 0.25f) < 1e-4f, "Kestrel fire interval must be 0.25s");
   Require(std::abs(kestrelSpec.reloadTime - 1.20f) < 1e-4f, "Kestrel reload time must be 1.20s");

   Require(mastiffSpec.name == "Mastiff", "Mastiff name must be Mastiff");
   Require(mastiffSpec.fireMode == FireMode::AUTOMATIC, "Mastiff must be automatic");
   Require(mastiffSpec.magazineSize == 24, "Mastiff magazine must hold 24 rounds");
   Require(std::abs(mastiffSpec.reloadTime - 1.50f) < 1e-4f, "Mastiff reload time must be 1.50s");
   Require(mastiffSpec.range > kestrelSpec.range, "Mastiff must outrange Kestrel");
   static_assert(STANDING_ACTOR_RENDER_LAYER == 1
                    && DROPPED_LOOT_RENDER_LAYER == renderer::LAYER_LOOT_INDEX
                    && FALLEN_ACTOR_RENDER_LAYER == renderer::LAYER_FALLEN_ACTOR_INDEX
                    && BLOOD_POOL_RENDER_LAYER == renderer::LAYER_BLOOD_POOL_INDEX,
                 "Combat render layer constants must map to dedicated Vulkan depth layers");

   // Verify exact depth order (smaller Z = closer to camera = drawn on top):
   // Projectiles(0) < StandingActor(1) < DroppedLoot(13) < FallenBody(12) < BloodPool(11) < LevelTiles(2..10)
   const float zProj = renderer::LAYERS.at(0U);
   const float zStanding = renderer::LAYERS.at(static_cast< size_t >(STANDING_ACTOR_RENDER_LAYER));
   const float zLoot = renderer::LAYERS.at(static_cast< size_t >(DROPPED_LOOT_RENDER_LAYER));
   const float zFallen = renderer::LAYERS.at(static_cast< size_t >(FALLEN_ACTOR_RENDER_LAYER));
   const float zBlood = renderer::LAYERS.at(static_cast< size_t >(BLOOD_POOL_RENDER_LAYER));
   const float zTopLevelTile = renderer::LAYERS.at(2U);
   Require(zProj < zStanding && zStanding < zLoot && zLoot < zFallen && zFallen < zBlood
              && zBlood < zTopLevelTile,
           "Render layer depths must strictly order: projectiles < living < loot < fallen < blood < level tiles");

   // Verify LAYER_DRAW_ORDER draws strictly back-to-front (descending Z) and LayerIndexFromDepth round-trips.
   for (size_t i = 0; i < renderer::NUM_LAYERS; ++i)
   {
      Require(renderer::LayerIndexFromDepth(renderer::LAYERS.at(i)) == static_cast< int32_t >(i),
              "LayerIndexFromDepth must round-trip every layer depth");
      if (i > 0U)
      {
         const float prevZ = renderer::LAYERS.at(renderer::LAYER_DRAW_ORDER.at(i - 1U));
         const float curZ = renderer::LAYERS.at(renderer::LAYER_DRAW_ORDER.at(i));
         Require(prevZ > curZ, "LAYER_DRAW_ORDER must draw strictly back-to-front (descending Z)");
      }
   }
   Require(std::abs(ComputePickupDrawSize(WeaponType::KESTREL, 120.0f) - 58.0f) < 1e-4f,
           "Kestrel pickup size at 120-unit character must be 58");
   Require(std::abs(ComputePickupDrawSize(WeaponType::MASTIFF, 120.0f) - 152.0f) < 1e-4f,
           "Mastiff pickup size at 120-unit character must be 152");
   Require(std::abs(ComputePickupDrawSize(WeaponType::KESTREL, 240.0f) - 116.0f) < 1e-4f,
           "Pickup draw size must scale proportionally with character size");

   Require(WeaponTypeFromName("Kestrel") == WeaponType::KESTREL, "Must parse Kestrel");
   Require(WeaponTypeFromName("glock") == WeaponType::KESTREL, "Must map legacy glock to Kestrel");
   Require(WeaponTypeFromName("Mastiff") == WeaponType::MASTIFF, "Must parse Mastiff");
   Require(WeaponTypeFromName("sniper rifle") == WeaponType::MASTIFF,
           "Must map legacy sniper rifle to Mastiff");
   Require(WeaponTypeFromName("banana") == WeaponType::NONE, "Unknown weapon must return NONE");

   Kestrel pistol;
   Require(pistol.CanFire(), "Fresh Kestrel must be ready to fire");
   Require(pistol.TryFire() == ShotAttemptResult::FIRED, "First Kestrel shot must succeed");
   Require(pistol.GetAmmoInMag() == 11, "Ammo must decrement after firing");
   Require(pistol.TryFire() == ShotAttemptResult::ON_COOLDOWN,
           "Immediate follow-up shot must be blocked by cooldown");

   // Advance past cooldown and empty magazine.
   for (int i = 0; i < 11; ++i)
   {
      Require(!pistol.Update(0.30f), "Cooldown tick must not report reload completion");
      Require(pistol.TryFire() == ShotAttemptResult::FIRED, "Remaining rounds must fire cleanly");
   }
   Require(pistol.GetAmmoInMag() == 0, "Magazine must be empty");
   Require(!pistol.Update(0.30f), "Non-reloading update must return false");
   Require(pistol.TryFire() == ShotAttemptResult::EMPTY_MAGAZINE,
           "Firing empty magazine must return EMPTY_MAGAZINE");

   const WeaponState savedEmptyState = pistol.GetState();

   Require(pistol.StartReload(), "Reload must start on empty magazine");
   Require(pistol.IsReloading(), "Weapon must report reloading");
   Require(pistol.TryFire() == ShotAttemptResult::RELOADING, "Cannot fire while reloading");
   Require(!pistol.Update(0.60f), "Halfway reload must not finish");
   Require(pistol.IsReloading(), "Must still be reloading halfway through");
   Require(pistol.Update(0.65f), "Completing reload duration must return true");
   Require(!pistol.IsReloading(), "Must no longer be reloading after completion");
   Require(pistol.GetAmmoInMag() == 12, "Magazine must refill after reload");
   Require(!pistol.StartReload(), "Full magazine must refuse reload");

   // Cancel reload test.
   Require(pistol.TryFire() == ShotAttemptResult::FIRED, "Shot after reload must succeed");
   Require(pistol.StartReload(), "Partial magazine must allow reload");
   pistol.CancelReload();
   Require(!pistol.IsReloading(), "CancelReload must clear reloading flag");
   Require(pistol.GetAmmoInMag() == 11, "CancelReload must not refill ammo");

   // State save/restore (rewind) test.
   pistol.SetState(savedEmptyState);
   Require(pistol.GetAmmoInMag() == 0 && !pistol.IsReloading(),
           "SetState must restore exact saved WeaponState for rewind");
}

void
TestArmedAndDeathAnimationResolvers()
{
   SpriteAnimationLibrary::Clear();

   Require(StripWeaponOrStateSuffix("RunnerKestrel") == "Runner", "Strip Kestrel suffix");
   Require(StripWeaponOrStateSuffix("RunnerMastiffDeath") == "Runner", "Strip MastiffDeath suffix");
   Require(StripWeaponOrStateSuffix("CourierFallen") == "Courier", "Strip Fallen suffix");
   Require(StripWeaponOrStateSuffix("RobotHoundDestruction") == "RobotHound",
           "Strip Destruction suffix");
   Require(StripWeaponOrStateSuffix("DeliveryDroneWreck") == "DeliveryDrone", "Strip Wreck suffix");

   for (const auto* actor :
        {"Runner", "Courier", "Mechanic", "Hacker", "Chef", "Commuter", "Medic"})
   {
      const auto kestrelChar = ResolveArmedAnimationCharacter(actor, WeaponType::KESTREL);
      const auto mastiffChar = ResolveArmedAnimationCharacter(actor, WeaponType::MASTIFF);
      Require(kestrelChar == std::string(actor) + "Kestrel",
              "Armed Kestrel character must resolve for every Relay human");
      Require(mastiffChar == std::string(actor) + "Mastiff",
              "Armed Mastiff character must resolve for every Relay human");

      const auto* kestrelSet =
         SpriteAnimationLibrary::GetAnimationSet(ARMED_ANIMATION_SHEET, kestrelChar);
      const auto* mastiffSet =
         SpriteAnimationLibrary::GetAnimationSet(ARMED_ANIMATION_SHEET, mastiffChar);
      Require(kestrelSet != nullptr && mastiffSet != nullptr, "Armed sets must load");

      const auto* kestrelShoot = kestrelSet->GetClip("Shoot");
      const auto* kestrelReload = kestrelSet->GetClip("Reload");
      const auto* mastiffShoot = mastiffSet->GetClip("Shoot");
      const auto* mastiffReload = mastiffSet->GetClip("Reload");
      Require(kestrelShoot != nullptr && kestrelShoot->frameCount == 6U && !kestrelShoot->loop,
              "Kestrel Shoot clip must be 6 non-looping frames");
      Require(kestrelReload != nullptr && kestrelReload->frameCount == 18U && !kestrelReload->loop,
              "Kestrel Reload clip must be 18 non-looping frames");
      Require(mastiffShoot != nullptr && mastiffShoot->frameCount == 6U && !mastiffShoot->loop,
              "Mastiff Shoot clip must be 6 non-looping frames");
      Require(mastiffReload != nullptr && mastiffReload->frameCount == 18U && !mastiffReload->loop,
              "Mastiff Reload clip must be 18 non-looping frames");

      Require(ResolveDeathAnimationCharacter(actor, WeaponType::KESTREL)
                 == std::string(actor) + "KestrelDeath",
              "Armed Kestrel death animation must resolve");
      Require(ResolveDeathAnimationCharacter(actor, WeaponType::MASTIFF)
                 == std::string(actor) + "MastiffDeath",
              "Armed Mastiff death animation must resolve");
      Require(ResolveDeathAnimationCharacter(actor, WeaponType::NONE)
                 == std::string(actor) + "Death",
              "Unarmed death animation must resolve");
      Require(ResolveFallenAnimationCharacter(actor) == std::string(actor) + "Fallen",
              "Fallen aftermath sprite must resolve");
      Require(!IsMechanicalCharacter(actor), "Human actor must not be mechanical");
   }

   Require(ResolveArmedAnimationCharacter("RobotHound", WeaponType::KESTREL).empty(),
           "RobotHound must not have armed human sprite");
   Require(DefaultEnemyWeaponForCharacter("RobotHound") == WeaponType::NONE,
           "RobotHound default weapon must be NONE");
   Require(DefaultEnemyWeaponForCharacter("Courier") == WeaponType::KESTREL,
           "Courier default weapon must be KESTREL");
   Require(DefaultEnemyWeaponForCharacter("Mechanic") == WeaponType::MASTIFF,
           "Mechanic default weapon must be MASTIFF");
   Require(DefaultEnemyWeaponForCharacter("Hacker") == WeaponType::MASTIFF,
           "Hacker default weapon must be MASTIFF");
   Require(ResolveDeathAnimationCharacter("RobotHound", WeaponType::NONE) == "RobotHoundDestruction",
           "RobotHound destruction animation must resolve");
   Require(ResolveDeathAnimationCharacter("DeliveryDrone", WeaponType::NONE)
              == "DeliveryDroneDestruction",
           "DeliveryDrone destruction animation must resolve");
   Require(ResolveFallenAnimationCharacter("RobotHound") == "RobotHoundWreck",
           "RobotHound wreck aftermath must resolve");
   Require(IsMechanicalCharacter("RobotHound") && IsMechanicalCharacter("DeliveryDrone"),
           "RobotHound and DeliveryDrone must be mechanical");

   Require(SpriteAnimationLibrary::GetAnimationSet(BLOOD_ANIMATION_SHEET, "BloodBurst") != nullptr,
           "BloodBurst animation set must load");
   Require(SpriteAnimationLibrary::GetAnimationSet(BLOOD_ANIMATION_SHEET, "BloodPool") != nullptr,
           "BloodPool animation set must load");
   Require(SpriteAnimationLibrary::GetAnimationSet(PICKUP_ANIMATION_SHEET, "Kestrel") != nullptr,
           "Kestrel pickup animation set must load");
   Require(SpriteAnimationLibrary::GetAnimationSet(PICKUP_ANIMATION_SHEET, "Mastiff") != nullptr,
           "Mastiff pickup animation set must load");
}

void
TestRuntimeAnimationSetSwitchAndRewind()
{
   SpriteAnimator animator;
   const SpriteAnimationConfig baseCfg = {
      .enabled = true,
      .sheetPath = "Relay/Animation/sequences.json",
      .character = "Runner",
      .clip = "Idle",
      .speed = 1.0f,
      .playing = true,
   };
   Require(animator.Configure(baseCfg), "Base Runner animator must configure");
   Require(animator.GetAnimationSet()->characterName == "Runner", "Initial set must be Runner");

   // Frame 0: base Runner Idle.
   animator.SaveState();
   animator.Step(time::milliseconds(100));

   // Frame 1: switch to RunnerKestrel Shoot.
   animator.SaveState();
   Require(animator.SwitchAnimationSet(ARMED_ANIMATION_SHEET, "RunnerKestrel", "Shoot", true),
           "Must switch to RunnerKestrel Shoot");
   Require(animator.GetAnimationSet()->characterName == "RunnerKestrel",
           "Active set must be RunnerKestrel");
   Require(animator.GetCurrentClip()->name == "Shoot", "Active clip must be Shoot");
   Require(std::abs(animator.GetSizeMultiplier() - 2.925f) < 1e-4f,
           "Armed sizeMultiplier must be 2.925");
   Require(std::abs(animator.GetForwardAngleOffset()) < 1e-4f,
           "RunnerKestrel forward offset must be east (0)");
   Require(animator.GetConfig().character == "Runner",
           "Runtime switch must not overwrite serialized base config");
   animator.Step(time::milliseconds(100));

   // Frame 2: switch to RunnerMastiff Reload.
   animator.SaveState();
   Require(animator.SwitchAnimationSet(ARMED_ANIMATION_SHEET, "RunnerMastiff", "Reload", true),
           "Must switch to RunnerMastiff Reload");
   Require(animator.GetAnimationSet()->characterName == "RunnerMastiff",
           "Active set must be RunnerMastiff");
   Require(animator.GetCurrentClip()->name == "Reload", "Active clip must be Reload");
   animator.Step(time::milliseconds(200));

   // Frame 3: switch to RunnerMastiffDeath Death.
   animator.SaveState();
   Require(animator.SwitchAnimationSet(COLLAPSE_ANIMATION_SHEET, "RunnerMastiffDeath", "Death", true),
           "Must switch to RunnerMastiffDeath");
   Require(animator.GetAnimationSet()->characterName == "RunnerMastiffDeath",
           "Active set must be RunnerMastiffDeath");
   Require(std::abs(animator.GetForwardAngleOffset() - (std::numbers::pi_v< float > * 0.5f)) < 1e-4f,
           "RunnerMastiffDeath forward offset must be north (+pi/2)");
   animator.Step(time::milliseconds(200));

   // Rewind Frame 3 -> back to RunnerMastiff Reload.
   animator.RestoreState();
   Require(animator.GetAnimationSet()->characterName == "RunnerMastiff",
           "Rewind 1 must restore RunnerMastiff");
   Require(animator.GetCurrentClip()->name == "Reload", "Rewind 1 must restore Reload clip");

   // Rewind Frame 2 -> back to RunnerKestrel Shoot.
   animator.RestoreState();
   Require(animator.GetAnimationSet()->characterName == "RunnerKestrel",
           "Rewind 2 must restore RunnerKestrel");
   Require(animator.GetCurrentClip()->name == "Shoot", "Rewind 2 must restore Shoot clip");

   // Rewind Frame 1 -> back to base Runner Idle.
   animator.RestoreState();
   Require(animator.GetAnimationSet()->characterName == "Runner",
           "Rewind 3 must restore base Runner");
   Require(animator.GetCurrentClip()->name == "Idle", "Rewind 3 must restore Idle clip");
}

void
TestBallisticsGeometry()
{
   // Direct center hit from x=0 to x=100 against circle at (50, 0) radius 10 -> hits at x=40 (t=0.4).
   const auto direct = IntersectSegmentCircle({0.0f, 0.0f}, {100.0f, 0.0f}, {50.0f, 0.0f}, 10.0f);
   Require(direct.hit, "Segment passing through circle center must hit");
   Require(std::abs(direct.t - 0.4f) < 1e-4f, "Entry t must be 0.4");
   Require(std::abs(direct.point.x - 40.0f) < 1e-3f && std::abs(direct.point.y) < 1e-3f,
           "Hit point must be (40, 0)");

   // Miss above circle.
   const auto miss = IntersectSegmentCircle({0.0f, 20.0f}, {100.0f, 20.0f}, {50.0f, 0.0f}, 10.0f);
   Require(!miss.hit, "Segment outside radius must miss");

   // Circle behind segment start.
   const auto behind = IntersectSegmentCircle({0.0f, 0.0f}, {100.0f, 0.0f}, {-50.0f, 0.0f}, 10.0f);
   Require(!behind.hit, "Circle behind segment start must miss");

   // Segment stops before circle.
   const auto shortSeg = IntersectSegmentCircle({0.0f, 0.0f}, {30.0f, 0.0f}, {50.0f, 0.0f}, 10.0f);
   Require(!shortSeg.hit, "Short segment stopping before circle must miss");

   // Start inside circle.
   const auto inside = IntersectSegmentCircle({52.0f, 0.0f}, {100.0f, 0.0f}, {50.0f, 0.0f}, 10.0f);
   Require(inside.hit && inside.t == 0.0f, "Segment starting inside circle must hit at t=0");

   // Spread rotation: +90 deg turns east (1,0) into north (0,1).
   const auto rotated =
      ApplySpreadToDirection({1.0f, 0.0f}, std::numbers::pi_v< float > * 0.5f);
   Require(std::abs(rotated.x) < 1e-4f && std::abs(rotated.y - 1.0f) < 1e-4f,
           "ApplySpreadToDirection(+pi/2) must rotate east to north");

   // Muzzle offset: Mastiff barrel extends further than Kestrel.
   const auto kestrelMuzzle = ComputeMuzzleWorldPosition({100.0f, 100.0f}, {1.0f, 0.0f},
                                                         {120.0f, 120.0f},
                                                         GetWeaponSpec(WeaponType::KESTREL));
   const auto mastiffMuzzle = ComputeMuzzleWorldPosition({100.0f, 100.0f}, {1.0f, 0.0f},
                                                         {120.0f, 120.0f},
                                                         GetWeaponSpec(WeaponType::MASTIFF));
   Require(kestrelMuzzle.x > 100.0f && mastiffMuzzle.x > kestrelMuzzle.x,
           "Mastiff muzzle must sit further forward than Kestrel muzzle");
}

void
TestCombatSystemHeadlessAndRewind()
{
   Level level;
   auto& combat = level.GetCombatSystem();
   combat.Initialize(false);
   Require(combat.IsInitialized(), "CombatSystem must initialize in headless mode");

   std::vector< CombatEvent > received;
   combat.AddEventListener([&received](const CombatEvent& event) { received.push_back(event); });

   // Level has default size (0,0), so any point outside is treated as blocked boundary (wall hit!).
   // Verify barrel-blocked wall hit triggers SHOT_FIRED + HIT_WALL + spark + muzzle light.
   combat.SpawnProjectile(level, {
                                    .shooterCenter = {100.0f, 100.0f},
                                    .muzzlePosition = {180.0f, 100.0f},
                                    .direction = {1.0f, 0.0f},
                                    .weaponType = WeaponType::KESTREL,
                                    .ownerId = 42,
                                    .ownerType = ObjectType::PLAYER,
                                 });
   Require(combat.GetActiveProjectileCount() == 0U,
           "Projectile immediately blocked by boundary must not remain airborne");
   Require(combat.GetActiveMuzzleLightCount() == 1U, "Shot must spawn muzzle flash light");
   Require(combat.GetActiveImpactEffectCount() == 1U, "Wall hit must spawn spark effect");
   Require(received.size() == 2U && received.at(0).type == CombatEventType::SHOT_FIRED
              && received.at(1).type == CombatEventType::HIT_WALL,
           "Barrel wall hit must emit SHOT_FIRED followed by HIT_WALL");

   // Advance time until muzzle light and wall spark expire.
   for (int step = 0; step < 12; ++step)
   {
      combat.Update(level, time::milliseconds(10), false);
   }
   Require(combat.GetActiveMuzzleLightCount() == 0U, "Muzzle light must decay after 65ms");
   Require(combat.GetActiveImpactEffectCount() == 0U, "Wall spark must decay after 85ms");

   // Rewind time 12 steps -> muzzle light and spark must come back to life!
   for (int step = 0; step < 12; ++step)
   {
      combat.Update(level, time::milliseconds(10), true);
   }
   Require(combat.GetActiveMuzzleLightCount() == 1U,
           "Rewinding must restore active muzzle flash light");
   Require(combat.GetActiveImpactEffectCount() == 1U, "Rewinding must restore active wall spark");

   // Verify blood impact and blood pool lifecycle + rewind.
   combat.SpawnBloodImpact({50.0f, 50.0f}, {1.0f, 0.0f}, false);
   combat.SpawnBloodPool({50.0f, 50.0f}, false);
   Require(combat.GetActiveBloodPoolCount() == 1U, "Blood pool must activate");
   combat.Update(level, time::milliseconds(16), false);
   combat.Update(level, time::milliseconds(16), true);
   Require(combat.GetActiveBloodPoolCount() == 1U, "Blood pool must persist across single rewind");

   // Verify spinning dropped weapon lifecycle, pickup, and rewind.
   const size_t eventsBeforeDrop = received.size();
   combat.SpawnDroppedWeapon(level, {100.0f, 100.0f}, {1.0f, 0.0f}, WeaponType::MASTIFF, 120.0f);
   Require(combat.GetActiveDroppedWeaponCount() == 1U, "Dropped Mastiff must activate");
   Require(received.size() == eventsBeforeDrop + 1U
              && received.back().type == CombatEventType::WEAPON_DROPPED
              && received.back().weaponType == WeaponType::MASTIFF,
           "Dropping weapon must emit WEAPON_DROPPED");

   // Advance past toss settle time so pickup becomes collectible.
   for (int step = 0; step < 20; ++step)
   {
      combat.Update(level, time::milliseconds(20), false);
   }
   Require(combat.FindNearbyDroppedWeapon({100.0f, 100.0f}, 80.0f) == WeaponType::MASTIFF,
           "Settled dropped Mastiff must be discoverable within pickup radius");

   WeaponType picked = WeaponType::NONE;
   Require(combat.TryPickupDroppedWeapon({100.0f, 100.0f}, 80.0f, picked)
              && picked == WeaponType::MASTIFF,
           "TryPickupDroppedWeapon must collect the dropped Mastiff");
   Require(combat.GetActiveDroppedWeaponCount() == 0U,
           "Picked-up dropped weapon must deactivate");
   Require(received.size() == eventsBeforeDrop + 2U
              && received.back().type == CombatEventType::WEAPON_PICKED_UP,
           "Picking up weapon must emit WEAPON_PICKED_UP");

   // Advance one frame and rewind -> dropped weapon must return to the floor!
   combat.Update(level, time::milliseconds(20), false);
   combat.Update(level, time::milliseconds(20), true);
   combat.Update(level, time::milliseconds(20), true);
   Require(combat.GetActiveDroppedWeaponCount() == 1U,
           "Rewinding past pickup must restore the spinning dropped weapon");

   combat.Shutdown();
   Require(!combat.IsInitialized(), "Shutdown must mark CombatSystem uninitialized");
}

void
TestHudResourceCalculations()
{
   Require(std::abs(ComputeHealthFraction(100, 100) - 1.0f) < 1e-4f, "Full HP must be 1.0");
   Require(std::abs(ComputeHealthFraction(50, 100) - 0.5f) < 1e-4f, "Half HP must be 0.5");
   Require(ComputeHealthFraction(-10, 100) == 0.0f, "Negative HP must clamp to 0");
   Require(ComputeHealthFraction(50, 0) == 0.0f, "Zero max HP must return 0");

   Require(std::abs(ComputeRewindFraction(3.0f, 3.0f) - 1.0f) < 1e-4f,
           "Full rewind duration must be 1.0");
   Require(std::abs(ComputeRewindFraction(1.5f, 3.0f) - 0.5f) < 1e-4f,
           "Half rewind duration must be 0.5");
   Require(ComputeRewindFraction(0.0f, 3.0f) == 0.0f, "Empty rewind duration must be 0");
   Require(ComputeRewindFraction(1.0f, 0.0f) == 0.0f, "Zero max rewind duration must return 0");

   Require(ComputeReloadProgress(false, 0.5f, 1.2f) == 0.0f,
           "Non-reloading weapon must report 0 reload progress");
   Require(std::abs(ComputeReloadProgress(true, 0.6f, 1.2f) - 0.5f) < 1e-4f,
           "Halfway reload must report 0.5 progress");
   Require(std::abs(ComputeReloadProgress(true, 0.0f, 1.2f) - 1.0f) < 1e-4f,
           "Completed reload must report 1.0 progress");
}

void
TestGameCameraZoomCaps()
{
   renderer::Camera camera;
   camera.Create({500.0f, 500.0f, 0.0f}, {1920, 1080}, renderer::Camera::originalLookAt,
                 renderer::Camera::originalUpVec, 5.0f, 1080.0f);
   camera.SetZoomLimits(Game::GAME_MIN_ZOOM_OUT, Game::GAME_MAX_ZOOM_IN);

   Require(std::abs(camera.GetZoomLevel()) < 1e-5f, "Initial camera zoom must be 0.0");
   Require(std::abs(camera.GetMinZoomOut() - Game::GAME_MIN_ZOOM_OUT) < 1e-5f,
           "Camera min zoom must match Game::GAME_MIN_ZOOM_OUT");
   Require(std::abs(camera.GetMaxZoomIn() - Game::GAME_MAX_ZOOM_IN) < 1e-5f,
           "Camera max zoom must match Game::GAME_MAX_ZOOM_IN");

   // Excessive zoom in must cap cleanly at GAME_MAX_ZOOM_IN.
   camera.Zoom(100.0f);
   Require(std::abs(camera.GetZoomLevel() - Game::GAME_MAX_ZOOM_IN) < 1e-5f,
           "Zooming in must cap at GAME_MAX_ZOOM_IN");

   // Excessive zoom out must cap cleanly at GAME_MIN_ZOOM_OUT.
   camera.Zoom(-100.0f);
   Require(std::abs(camera.GetZoomLevel() - Game::GAME_MIN_ZOOM_OUT) < 1e-5f,
           "Zooming out must cap at GAME_MIN_ZOOM_OUT");

   // ResetZoom returns to 0.0.
   camera.ResetZoom();
   Require(std::abs(camera.GetZoomLevel()) < 1e-5f, "ResetZoom must restore zoom to 0.0");

   // Guard against unsafe extreme minZoomOut that would invert ortho projection.
   camera.SetZoomLimits(-5.0f, 0.5f);
   Require(camera.GetMinZoomOut() > -2.0f,
           "Camera::SetZoomLimits must keep ortho denominator strictly positive");
}

void
TestFallenBodyScaleAndOccupiedCellPlacement()
{
   Require(FALLEN_HUMAN_BODY_SCALE > 0.4f && FALLEN_HUMAN_BODY_SCALE < 0.8f,
           "Fallen human body scale must reduce giant ~290u sprites to proportional floor size");

   // 1. Opaque bounding box calculation from AlphaMask.
   std::vector< uint8_t > rgba(static_cast< size_t >(16U) * 16U * 4U, 0U);
   for (uint32_t y = 2U; y < 14U; ++y)
   {
      for (uint32_t x = 4U; x < 12U; ++x)
      {
         rgba.at((((y * 16U) + x) * 4U) + 3U) = 255U;
      }
   }
   const auto mask = AlphaMask::FromRgba(rgba.data(), 16U, 16U);
   const auto opaqueBox =
      ComputeOpaqueBoundingSize(&mask, {0.0f, 0.0f, 1.0f, 1.0f}, {200.0f, 200.0f});
   Require(std::abs(opaqueBox.x - 100.0f) < 1e-3f && std::abs(opaqueBox.y - 150.0f) < 1e-3f,
           "ComputeOpaqueBoundingSize must match exact opaque pixel span (50% x 75%)");

   // 2. Occupied-cell placement avoidance on a 640x640 (20x20 tiles at 32px) grid.
   constexpr uint32_t tileSize = 32U;
   const glm::ivec2 levelSize{640, 640};
   PathFinder pf;
   pf.InitializeGrid(levelSize, tileSize);

   const glm::vec2 bodyBox{96.0f, 160.0f};

   // Open floor -> stays right at death origin and preferred angle.
   const auto openPlace =
      FindFreeFallenBodyPlacementOnGrid(pf, levelSize, tileSize, {320.0f, 320.0f}, bodyBox, 0.0f);
   if (!openPlace.has_value())
   {
      throw std::runtime_error("Open floor must produce a valid fallen placement");
   }
   const auto openVal = *openPlace;
   Require(glm::length(openVal.position - glm::vec2{320.0f, 320.0f}) < 1e-3f
              && std::abs(openVal.angle) < 1e-4f,
           "Open floor must keep body at exact death origin and preferred angle");

   // Place a solid wall occupying tiles x = 0..4 (x = 0..160px) across all y.
   for (int32_t y = 0; y < pf.GetGridHeight(); ++y)
   {
      for (int32_t x = 0; x <= 4; ++x)
      {
         pf.SetNodeOccupied({x, y}, 500U);
      }
   }

   // Character dies right beside the wall at x=180 (bodyBox half-width=48 -> reaches x=132 into wall!).
   const glm::vec2 nearWallOrigin{180.0f, 320.0f};
   Require(DoesBoxOverlapOccupiedCells(pf, levelSize, tileSize, nearWallOrigin, bodyBox, 0.0f),
           "Raw death spot next to wall must report occupied-cell overlap");

   const auto wallCleared =
      FindFreeFallenBodyPlacementOnGrid(pf, levelSize, tileSize, nearWallOrigin, bodyBox, 0.0f);
   if (!wallCleared.has_value())
   {
      throw std::runtime_error("Near-wall death must find a clear placement");
   }
   const auto wallVal = *wallCleared;
   Require(!DoesBoxOverlapOccupiedCells(pf, levelSize, tileSize, wallVal.position, bodyBox,
                                        wallVal.angle),
           "Resolved fallen body bounding box must NOT collide with any occupied cell");

   // Narrow horizontal corridor (free y = 256..384 = 128px tall; walls above & below):
   // Body (96x160) does not fit vertically at angle=0 (160 > 128), but fits cleanly when rotated 90 deg!
   PathFinder corridorPf;
   corridorPf.InitializeGrid(levelSize, tileSize);
   for (int32_t x = 0; x < corridorPf.GetGridWidth(); ++x)
   {
      for (int32_t y = 0; y < 8; ++y)
      {
         corridorPf.SetNodeOccupied({x, y}, 501U);
      }
      for (int32_t y = 12; y < corridorPf.GetGridHeight(); ++y)
      {
         corridorPf.SetNodeOccupied({x, y}, 502U);
      }
   }
   const glm::vec2 corridorCenter{320.0f, 320.0f};
   Require(DoesBoxOverlapOccupiedCells(corridorPf, levelSize, tileSize, corridorCenter, bodyBox,
                                       0.0f),
           "160px-tall body must collide vertically in 128px-tall corridor");
   const auto rotatedPlace = FindFreeFallenBodyPlacementOnGrid(corridorPf, levelSize, tileSize,
                                                               corridorCenter, bodyBox, 0.0f);
   if (!rotatedPlace.has_value())
   {
      throw std::runtime_error("Corridor death must find rotated placement");
   }
   const auto rotatedVal = *rotatedPlace;
   Require(glm::length(rotatedVal.position - corridorCenter) < 1e-3f,
           "Corridor body should rotate in place rather than displace unnecessarily");
   Require(!DoesBoxOverlapOccupiedCells(corridorPf, levelSize, tileSize, rotatedVal.position,
                                        bodyBox, rotatedVal.angle),
           "Rotated corridor body must not overlap any occupied cell");
}

void
TestFinitePerTypeAmmoAndLoot()
{
   AmmoPool pool;
   pool.ResetToDefaults();
   Require(pool.Get(AmmoType::PISTOL) == GetWeaponSpec(WeaponType::KESTREL).startingReserveAmmo,
           "Default pistol reserve ammo must match Kestrel spec");
   Require(pool.Get(AmmoType::RIFLE) == GetWeaponSpec(WeaponType::MASTIFF).startingReserveAmmo,
           "Default rifle reserve ammo must match Mastiff spec");

   Kestrel pistol;
   const Mastiff rifle;
   Require(pistol.GetAmmoType() == AmmoType::PISTOL && rifle.GetAmmoType() == AmmoType::RIFLE,
           "Kestrel must use pistol ammo and Mastiff must use rifle ammo");

   // Fire 5 pistol rounds and reload from pistol reserve only (rifle reserve must stay untouched).
   for (int i = 0; i < 5; ++i)
   {
      Require(pistol.TryFire() == ShotAttemptResult::FIRED, "Pistol fire must succeed");
      (void)pistol.Update(0.30f, pool);
   }
   const int32_t pistolBefore = pool.Get(AmmoType::PISTOL);
   const int32_t rifleBefore = pool.Get(AmmoType::RIFLE);
   Require(pistol.StartReload(pool.Get(AmmoType::PISTOL)), "Reload must start when reserve > 0");
   Require(pistol.Update(1.25f, pool), "Reload must complete after reloadTime");
   Require(pistol.GetAmmoInMag() == 12, "Pistol magazine must refill to 12");
   Require(pool.Get(AmmoType::PISTOL) == pistolBefore - 5,
           "Pistol reload must consume exact rounds needed from pistol reserve");
   Require(pool.Get(AmmoType::RIFLE) == rifleBefore,
           "Pistol reload must not modify rifle reserve");

   // Partial reload when reserve has fewer rounds than needed, then block reload at 0 reserve.
   pool.pistolAmmo = 3;
   for (int i = 0; i < 6; ++i)
   {
      Require(pistol.TryFire() == ShotAttemptResult::FIRED, "Pistol fire must succeed");
      (void)pistol.Update(0.30f, pool);
   }
   Require(pistol.GetAmmoInMag() == 6, "Six rounds should remain");
   Require(pistol.StartReload(pool.Get(AmmoType::PISTOL)), "Reload must start with 3 reserve");
   Require(pistol.Update(1.25f, pool), "Partial reload must finish");
   Require(pistol.GetAmmoInMag() == 9 && pool.Get(AmmoType::PISTOL) == 0,
           "Partial reload must load only the 3 available reserve rounds");
   Require(!pistol.StartReload(pool.Get(AmmoType::PISTOL)),
           "Reload must refuse to start when reserve ammo is 0");

   // Looting Kestrel awards pistol ammo; looting Mastiff awards rifle ammo (clamped to max cap).
   const int32_t addedPistol =
      pool.Add(GetWeaponSpec(WeaponType::KESTREL).ammoType,
               GetWeaponSpec(WeaponType::KESTREL).lootAmmoAward);
   Require(addedPistol == GetWeaponSpec(WeaponType::KESTREL).lootAmmoAward
              && pool.Get(AmmoType::PISTOL) == addedPistol,
           "Looting Kestrel must award pistol reserve ammo");

   const int32_t rifleBeforeLoot = pool.Get(AmmoType::RIFLE);
   const int32_t addedRifle =
      pool.Add(GetWeaponSpec(WeaponType::MASTIFF).ammoType,
               GetWeaponSpec(WeaponType::MASTIFF).lootAmmoAward);
   Require(addedRifle == GetWeaponSpec(WeaponType::MASTIFF).lootAmmoAward
              && pool.Get(AmmoType::RIFLE) == rifleBeforeLoot + addedRifle,
           "Looting Mastiff must award rifle reserve ammo");

   // Cap enforcement.
   (void)pool.Add(AmmoType::PISTOL, 9999);
   Require(pool.Get(AmmoType::PISTOL) == pool.GetMax(AmmoType::PISTOL) && pool.IsFull(AmmoType::PISTOL),
           "Reserve ammo must cap at maxReserveAmmo");
}

void
TestTimeBasedRewindAndSlowerRecharge()
{
   SimulationConfig sim;
   Require(std::abs(sim.rewindSeconds - 3.0f) < 1e-4f,
           "Default rewind capacity must be 3.0 seconds");
   Require(sim.rewindRechargeRate > 0.0f && sim.rewindRechargeRate < 0.6f,
           "Default rewind recharge rate must recharge slower than real time");

   // Frame capacity scales with TargetFPS so rewind duration stays 3.0s at any FPS.
   sim.targetFps = 240.0f;
   Require(sim.MaxRewindFrames() == 721, "3.0s at 240 FPS must allocate 721 frames");
   sim.targetFps = 120.0f;
   Require(sim.MaxRewindFrames() == 361, "3.0s at 120 FPS must allocate 361 frames");

   // Step forward for 1.0s at 100 FPS (dt = 0.01s) with rechargeRate = 0.35 -> 0.35s charge!
   RewindResource rewind;
   const float dt = 0.01f;
   const int32_t maxFrames = 300;
   for (int i = 0; i < 100; ++i)
   {
      rewind.StepForward(dt, maxFrames, 100.0f, 3.0f, 0.35f);
   }
   Require(rewind.recordedFrames == 100, "1.0s at 100 FPS must record 100 frames");
   Require(std::abs(rewind.chargeSeconds - 0.35f) < 1e-3f,
           "1.0s forward play at 0.35x recharge must yield 0.35s rewind charge");

   // Step forward another 9.0s -> charge must cap cleanly at 3.0s!
   for (int i = 0; i < 900; ++i)
   {
      rewind.StepForward(dt, maxFrames, 100.0f, 3.0f, 0.35f);
   }
   Require(rewind.recordedFrames == maxFrames, "Recorded frames must cap at maxFrames");
   Require(std::abs(rewind.chargeSeconds - 3.0f) < 1e-3f, "Rewind charge must cap at 3.0s");

   // Rewind for 1.0s (100 ticks) -> drains 1.0s of charge, leaving 2.0s.
   for (int i = 0; i < 100; ++i)
   {
      Require(rewind.TryStepReverse(dt), "Reverse step must succeed while charge remains");
   }
   Require(std::abs(rewind.chargeSeconds - 2.0f) < 1e-3f,
           "1.0s of rewinding must drain 1.0s of charge");

   // Drain remaining 2.0s -> further reverse steps must stop cleanly!
   for (int i = 0; i < 200; ++i)
   {
      Require(rewind.TryStepReverse(dt), "Remaining 2.0s reverse steps must succeed");
   }
   Require(!rewind.TryStepReverse(dt) && rewind.chargeSeconds == 0.0f,
           "Rewind must stop cleanly once 3.0s charge is exhausted");
}

void
TestCrosshairViewportAndGap()
{
   Require(IsCursorInsideViewport({640.0f, 360.0f}, {1280.0f, 720.0f}),
           "Center cursor must be inside viewport");
   Require(IsCursorInsideViewport({0.0f, 0.0f}, {1280.0f, 720.0f}),
           "Top-left boundary must be inside viewport");
   Require(!IsCursorInsideViewport({-1.0f, 100.0f}, {1280.0f, 720.0f}),
           "Negative cursor X must be outside viewport");
   Require(!IsCursorInsideViewport({1281.0f, 100.0f}, {1280.0f, 720.0f}),
           "Cursor beyond display width must be outside viewport");
   Require(!IsCursorInsideViewport({10.0f, 10.0f}, {0.0f, 720.0f}),
           "Zero-sized viewport must reject cursor");

   const float kestrelGap = ComputeCrosshairGap(WeaponType::KESTREL, false, 1.0f);
   const float mastiffGap = ComputeCrosshairGap(WeaponType::MASTIFF, false, 1.0f);
   const float reloadGap = ComputeCrosshairGap(WeaponType::KESTREL, true, 1.0f);
   Require(mastiffGap > kestrelGap, "Mastiff reticle gap must be wider than Kestrel");
   Require(reloadGap > kestrelGap, "Reloading must expand reticle gap");
   Require(std::abs(ComputeCrosshairGap(WeaponType::KESTREL, false, 2.0f) - (kestrelGap * 2.0f))
              < 1e-4f,
           "Crosshair gap must scale linearly with UI scale");
}

void
TestPlayerStartingLoadoutsAndEnemyWeapons()
{
   const auto allTypes = GetAllWeaponTypes();
   const auto availableWeapons = GetAllAvailableWeapons();
   Require(allTypes.size() == availableWeapons.size() + 1U && allTypes.front() == WeaponType::NONE,
           "GetAllWeaponTypes must include NONE followed by all available weapons");
   Require(availableWeapons.size() == 2U, "Currently Kestrel and Mastiff must be registered");

   Player player;
   player.ConfigureWeapons({"Kestrel"});
   Require(player.GetRangedWeaponSlot(0) == WeaponType::KESTREL
              && player.GetRangedWeaponSlot(1) == WeaponType::NONE,
           "Configuring single Kestrel must fill slot 1 and leave slot 2 empty");
   Require(player.GetCurrentWeaponType() == WeaponType::KESTREL,
           "Player configured with Kestrel must start with Kestrel");
   Require(player.HasWeapon(WeaponType::KESTREL) && !player.HasWeapon(WeaponType::MASTIFF),
           "Player configured with Kestrel only must not own Mastiff yet");
   Require(player.GetReserveAmmo(AmmoType::PISTOL) > 0 && player.GetReserveAmmo(AmmoType::RIFLE) == 0,
           "Player starting with Kestrel only must have pistol reserve and zero rifle reserve");
   Require(player.GetWeapons() == (std::vector< std::string >{"Kestrel", "None"}),
           "GetWeapons must serialize both ranged slots");

   // Attempting to switch to empty slot 2 must keep slot 1 Kestrel equipped.
   player.ChangeWeapon(1);
   Require(player.GetCurrentWeaponType() == WeaponType::KESTREL,
           "Cannot switch to empty ranged slot 2");

   // Looting a dropped Mastiff must place it in empty slot 2, equip it, and award rifle reserve ammo.
   player.LootDroppedWeapon(WeaponType::MASTIFF, true);
   Require(player.GetRangedWeaponSlot(1) == WeaponType::MASTIFF
              && player.GetCurrentWeaponType() == WeaponType::MASTIFF,
           "Looting dropped Mastiff must fill empty slot 2 and equip Mastiff");
   Require(player.GetReserveAmmo(AmmoType::RIFLE) == GetWeaponSpec(WeaponType::MASTIFF).lootAmmoAward,
           "Looting Mastiff must award rifle loot ammo");

   // Configured starting slots for serialization must stay [Kestrel, None] even after mid-run loot.
   Require(player.GetWeapons() == (std::vector< std::string >{"Kestrel", "None"}),
           "GetWeapons must preserve configured starting ranged slots");

   // Independent slot editing (e.g., Slot 1 = None, Slot 2 = Mastiff).
   player.SetRangedWeaponSlot(0, WeaponType::NONE);
   player.SetRangedWeaponSlot(1, WeaponType::MASTIFF);
   Require(player.GetConfiguredRangedWeaponSlot(0) == WeaponType::NONE
              && player.GetConfiguredRangedWeaponSlot(1) == WeaponType::MASTIFF,
           "SetRangedWeaponSlot must independently configure each ranged slot");
   Require(player.GetCurrentWeaponIndex() == 1
              && player.GetCurrentWeaponType() == WeaponType::MASTIFF,
           "With slot 1 empty and slot 2 Mastiff, slot 2 must be initially equipped");
   Require(player.GetWeapons() == (std::vector< std::string >{"None", "Mastiff"}),
           "GetWeapons must preserve exact slot 1 and slot 2 order");

   // Both slots empty -> unarmed until looting.
   player.ConfigureWeapons({"None", "None"});
   Require(player.GetCurrentWeaponType() == WeaponType::NONE && player.GetCurrentWeapon() == nullptr
              && player.GetWeapons() == (std::vector< std::string >{"None", "None"}),
           "Player configured with both slots None must start unarmed");
   player.LootDroppedWeapon(WeaponType::KESTREL, false);
   Require(player.GetRangedWeaponSlot(0) == WeaponType::KESTREL
              && player.GetCurrentWeaponType() == WeaponType::KESTREL,
           "Auto-looting a weapon while unarmed must fill slot 1 and equip it");

   // Reversed slot order: Slot 1 = Mastiff, Slot 2 = Kestrel.
   player.ConfigureWeapons({"Mastiff", "Kestrel"});
   Require(player.GetRangedWeaponSlot(0) == WeaponType::MASTIFF
              && player.GetRangedWeaponSlot(1) == WeaponType::KESTREL
              && player.GetCurrentWeaponIndex() == 0
              && player.GetCurrentWeaponType() == WeaponType::MASTIFF,
           "Configuring [Mastiff, Kestrel] must equip Mastiff in slot 1 and Kestrel in slot 2");
   player.CycleWeapon(1);
   Require(player.GetCurrentWeaponIndex() == 1
              && player.GetCurrentWeaponType() == WeaponType::KESTREL,
           "Cycling weapon must switch from slot 1 Mastiff to slot 2 Kestrel");
   Require(player.GetWeapons() == (std::vector< std::string >{"Mastiff", "Kestrel"}),
           "GetWeapons must preserve [Mastiff, Kestrel] slot order");

   // Enemy explicit weapon configuration (works in Editor & Game mode).
   Enemy enemy;
   enemy.EquipWeapon(WeaponType::MASTIFF);
   Require(enemy.GetWeaponType() == WeaponType::MASTIFF,
           "Enemy EquipWeapon must store Mastiff");
   enemy.EquipWeapon(WeaponType::KESTREL);
   Require(enemy.GetWeaponType() == WeaponType::KESTREL,
           "Enemy EquipWeapon must store Kestrel");
   enemy.EquipWeapon(WeaponType::NONE);
   Require(enemy.GetWeaponType() == WeaponType::NONE,
           "Enemy EquipWeapon must support None");
}

void
TestWeaponCameraShake()
{
   const auto& kestrel = GetWeaponSpec(WeaponType::KESTREL);
   const auto& mastiff = GetWeaponSpec(WeaponType::MASTIFF);
   Require(kestrel.cameraShakeIntensity > 0.0f && kestrel.cameraShakeDuration > 0.0f,
           "Kestrel must have subtle non-zero camera shake");
   Require(mastiff.cameraShakeIntensity > kestrel.cameraShakeIntensity
              && mastiff.cameraShakeDuration > kestrel.cameraShakeDuration,
           "Mastiff rifle must shake stronger and longer than Kestrel pistol");

   CameraShakeState kestrelShake;
   kestrelShake.Trigger(kestrel.cameraShakeIntensity, kestrel.cameraShakeDuration, {-1.0f, 0.0f});
   const glm::vec2 kestrelOffset = kestrelShake.Update(0.01f);

   CameraShakeState mastiffShake;
   mastiffShake.Trigger(mastiff.cameraShakeIntensity, mastiff.cameraShakeDuration, {-1.0f, 0.0f});
   const glm::vec2 mastiffOffset = mastiffShake.Update(0.01f);

   Require(glm::length(kestrelOffset) > 0.0f && glm::length(mastiffOffset) > glm::length(kestrelOffset),
           "Mastiff camera shake offset must exceed Kestrel camera shake offset");

   // Shake must decay cleanly to zero once duration elapses.
   const glm::vec2 settled = mastiffShake.Update(mastiff.cameraShakeDuration + 0.05f);
   Require(glm::length(settled) == 0.0f, "Camera shake must settle to zero after duration");

   // Repeated automatic shots must stay bounded.
   for (int i = 0; i < 10; ++i)
   {
      mastiffShake.Trigger(mastiff.cameraShakeIntensity, mastiff.cameraShakeDuration, {-1.0f, 0.0f});
      const glm::vec2 burstOffset = mastiffShake.Update(0.01f);
      Require(glm::length(burstOffset) <= (mastiff.cameraShakeIntensity * 2.0f),
              "Repeated rapid-fire camera shake must remain smoothly bounded");
   }

   mastiffShake.Reset();
   Require(glm::length(mastiffShake.Update(0.01f)) == 0.0f,
           "Reset must immediately clear camera shake");
}

} // namespace

int
main()
{
   try
   {
      TestWeaponSpecsAndLifecycle();
      TestArmedAndDeathAnimationResolvers();
      TestRuntimeAnimationSetSwitchAndRewind();
      TestBallisticsGeometry();
      TestCombatSystemHeadlessAndRewind();
      TestHudResourceCalculations();
      TestGameCameraZoomCaps();
      TestFallenBodyScaleAndOccupiedCellPlacement();
      TestFinitePerTypeAmmoAndLoot();
      TestTimeBasedRewindAndSlowerRecharge();
      TestCrosshairViewportAndGap();
      TestPlayerStartingLoadoutsAndEnemyWeapons();
      TestWeaponCameraShake();
      std::cout << "Weapon specs, armed/death sprites, ballistics, and combat rewind tests passed\n";
      return EXIT_SUCCESS;
   }
   catch (const std::exception& error)
   {
      std::cerr << "shooting_tests failed: " << error.what() << "\n";
      return EXIT_FAILURE;
   }
}
