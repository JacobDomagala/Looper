#include "game/sprite_animation.hpp"
#include "renderer/types.hpp"
#include "utils/file_manager.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

using namespace looper;
using namespace looper::renderer;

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
TestSpriteSheetPacking()
{
   Require(PackSpriteSheetFrame({}) == 0.0f, "Default non-atlas frame must pack to 0");
   Require(!UnpackSpriteSheetFrame(0.0f).IsAtlas(), "Unpacking 0 must produce non-atlas frame");
   Require(PackSpriteSheetFrame({.columns = 0, .rows = 7, .frameIndex = 2}) == 0.0f,
           "Zero-dimension grid must pack to 0");

   for (uint32_t frame = 0; frame < 56U; ++frame)
   {
      const SpriteSheetFrame input = {.columns = 8, .rows = 7, .frameIndex = frame};
      const float packed = PackSpriteSheetFrame(input);
      Require(packed > 0.0f, "Atlas frame must pack to positive float");
      const auto unpacked = UnpackSpriteSheetFrame(packed);
      Require(unpacked == input, "Atlas frame must round trip exactly");
   }

   const auto clamped = UnpackSpriteSheetFrame(
      PackSpriteSheetFrame({.columns = 8, .rows = 7, .frameIndex = 999}));
   Require(clamped.columns == 8U && clamped.rows == 7U && clamped.frameIndex == 55U,
           "Out-of-range frame index must clamp to last cell");
}

void
TestAnimationLibrary()
{
   SpriteAnimationLibrary::Clear();

   const auto sheets = SpriteAnimationLibrary::DiscoverAvailableSheets();
   Require(std::ranges::find(sheets, "Relay/Animation/sequences.json") != sheets.end(),
           "DiscoverAvailableSheets must find Relay/Animation/sequences.json");

   const auto characters =
      SpriteAnimationLibrary::GetCharactersInSheet("Relay/Animation/sequences.json");
   Require(characters.size() == 9U, "Relay animation sheet must contain 9 characters");

   const auto* runner =
      SpriteAnimationLibrary::GetAnimationSet("Relay/Animation/sequences.json", "Runner");
   Require(runner != nullptr, "Runner animation set must load");
   Require(runner->columns == 8U && runner->rows == 7U, "Runner sheet must be 8x7");
   Require(std::abs(runner->sizeMultiplier - 1.44140625f) < 1e-5f,
           "Runner sizeMultiplier must match sequences.json");
   Require(std::abs(runner->forwardAngleOffset) < 1e-5f, "Runner forward offset must be east (0)");
   Require(runner->GetDefaultClipName() == "Idle", "Runner default clip must be Idle");
   Require(runner->clips.size() == 5U, "Runner must have 5 clips");
   Require(std::filesystem::exists(IMAGES_DIR / runner->albedoTexture),
           "Runner albedo atlas must exist");
   Require(std::filesystem::exists(IMAGES_DIR / runner->normalTexture),
           "Runner normal atlas must exist");

   const auto* drone =
      SpriteAnimationLibrary::GetAnimationSet("Relay/Animation/sequences.json", "DeliveryDrone");
   Require(drone != nullptr, "DeliveryDrone animation set must load");
   Require(std::abs(drone->sizeMultiplier - 1.125f) < 1e-5f,
           "DeliveryDrone sizeMultiplier must match sequences.json");
   Require(std::abs(drone->forwardAngleOffset - (std::numbers::pi_v< float > * 0.5f)) < 1e-5f,
           "DeliveryDrone forward offset must be north (+pi/2)");
   Require(drone->GetDefaultClipName() == "Hover", "DeliveryDrone default clip must be Hover");

   const auto* autoChef =
      SpriteAnimationLibrary::FindAnimationSetForTexture("Relay/Albedo/Chef_Albedo.png");
   Require(autoChef != nullptr && autoChef->characterName == "Chef",
           "Auto-discovery must match static Relay/Albedo/Chef_Albedo.png");

   const auto* autoHound =
      SpriteAnimationLibrary::FindAnimationSetForTexture("Relay/Animation/RobotHound_Albedo.png");
   Require(autoHound != nullptr && autoHound->characterName == "RobotHound",
           "Auto-discovery must match atlas Relay/Animation/RobotHound_Albedo.png");

   Require(SpriteAnimationLibrary::FindAnimationSetForTexture("Relay/Albedo/Bench_Albedo.png")
              == nullptr,
           "Static props without animations must return nullptr");
   Require(SpriteAnimationLibrary::FindAnimationSetForTexture("Relay/Albedo/Tree_Albedo.png")
              == nullptr,
           "Static trees without animations must return nullptr");
}

void
TestAnimatorPlaybackAndReverse()
{
   SpriteAnimator animator;
   const SpriteAnimationConfig cfg = {
      .enabled = true,
      .sheetPath = "Relay/Animation/sequences.json",
      .character = "Runner",
      .clip = "Idle",
      .speed = 1.0f,
      .playing = true,
   };
   Require(animator.Configure(cfg), "Runner animator must configure");
   Require(animator.IsActive(), "Configured animator must be active");
   Require(animator.GetCurrentSheetFrame()
              == SpriteSheetFrame{.columns = 8, .rows = 7, .frameIndex = 0},
           "Idle must start at frame 0");

   // Idle runs at 6 fps -> 12 frames = 2000 ms loop. Advance 1000 ms -> frame 6.
   animator.UpdatePreview(time::milliseconds(1000.0f));
   Require(animator.GetCurrentFrameInClip() == 6U, "Idle at 1000ms must be frame 6");

   // Advance another 1000 ms -> wraps to frame 0.
   animator.UpdatePreview(time::milliseconds(1000.0f));
   Require(animator.GetCurrentFrameInClip() == 0U && !animator.IsFinished(),
           "Looping Idle must wrap around without finishing");

   // One-shot Hit clip: start=48, count=8, fps=16 (500 ms total).
   Require(animator.SetClip("Hit", true), "Switching to Hit clip must succeed");
   Require(animator.GetCurrentSheetFrame()
              == SpriteSheetFrame{.columns = 8, .rows = 7, .frameIndex = 48},
           "Hit must start at sheet frame 48");
   animator.UpdatePreview(time::milliseconds(600.0f));
   Require(animator.IsFinished() && animator.GetCurrentFrameInClip() == 7U
              && animator.GetCurrentSheetFrame().frameIndex == 55U,
           "One-shot Hit must finish and hold on last frame (55)");

   // Scrubbing and speed control.
   animator.SetFrameInClip(3U);
   Require(animator.GetCurrentFrameInClip() == 3U && !animator.IsFinished(),
           "SetFrameInClip must seek inside clip");
   animator.SetSpeed(2.0f);
   Require(animator.GetConfig().speed == 2.0f, "Speed update must persist");

   // Time-reversal test across clip transitions.
   Require(animator.Configure(cfg), "Animator reconfigure for reverse test must succeed");
   std::vector< std::pair< std::string, uint32_t > > history;

   for (int step = 0; step < 12; ++step)
   {
      history.emplace_back(animator.GetCurrentClip()->name,
                           animator.GetCurrentSheetFrame().frameIndex);
      animator.SaveState();
      if (step == 4)
      {
         Require(animator.SetClip("Walk"), "Switch to Walk must succeed");
      }
      else if (step == 8)
      {
         Require(animator.SetClip("Hit", true), "Switch to Hit must succeed");
      }
      animator.Step(time::milliseconds(100.0f));
   }

   for (size_t i = history.size(); i > 0; --i)
   {
      animator.RestoreState();
      const auto& [expectedClip, expectedFrame] = history.at(i - 1U);
      Require(animator.GetCurrentClip()->name == expectedClip
                 && animator.GetCurrentSheetFrame().frameIndex == expectedFrame,
              "Time reversal must restore exact clip and sheet frame");
   }
}

void
TestJsonPersistenceAndRelayMarket()
{
   const SpriteAnimationConfig input = {
      .enabled = true,
      .sheetPath = "Relay/Animation/sequences.json",
      .character = "DeliveryDrone",
      .clip = "Hover",
      .speed = 1.25f,
      .playing = false,
   };
   const auto restored = ReadSpriteAnimationConfig(WriteSpriteAnimationConfig(input));
   Require(restored == input, "SpriteAnimationConfig must round trip through JSON");

   const auto malformed = ReadSpriteAnimationConfig({
      {"enabled", "bad"},
      {"sheet", 42},
      {"speed", std::numeric_limits< float >::quiet_NaN()},
      {"playing", "nope"},
   });
   Require(!malformed.enabled && malformed.sheetPath.empty() && malformed.speed == 1.0f
              && malformed.playing,
           "Malformed JSON fields must fall back safely");

   const auto clampedSpeed = ReadSpriteAnimationConfig({{"speed", 99.0f}});
   Require(clampedSpeed.speed == 5.0f, "Excessive speed must clamp to upper bound");

   // Verify RelayMarket.dgl animation entries.
   const auto levelJson = FileManager::LoadJsonFile((LEVELS_DIR / "RelayMarket.dgl").string());
   size_t animatedEntities = 0;

   auto const verifyEntry = [&animatedEntities](const nlohmann::json& entry) {
      const auto it = entry.find("sprite_animation");
      if (it == entry.end())
      {
         return;
      }
      const auto cfg = ReadSpriteAnimationConfig(*it);
      Require(cfg.enabled, "RelayMarket sprite_animation entries must be enabled");
      const auto* set = SpriteAnimationLibrary::GetAnimationSet(cfg.sheetPath, cfg.character);
      Require(set != nullptr, "RelayMarket animation character must exist in sequences.json");
      Require(set->GetClip(cfg.clip) != nullptr, "RelayMarket animation clip must exist");
      Require(std::filesystem::exists(IMAGES_DIR / set->albedoTexture),
              "RelayMarket animation albedo atlas must exist on disk");
      ++animatedEntities;
   };

   verifyEntry(levelJson.at("PLAYER"));
   for (const auto& enemy : levelJson.at("ENEMIES"))
   {
      verifyEntry(enemy);
   }
   for (const auto& obj : levelJson.at("OBJECTS"))
   {
      verifyEntry(obj);
   }

   Require(animatedEntities == 11U,
           "RelayMarket.dgl must have all 11 animatable entities configured");
}

} // namespace

int
main()
try
{
   TestSpriteSheetPacking();
   TestAnimationLibrary();
   TestAnimatorPlaybackAndReverse();
   TestJsonPersistenceAndRelayMarket();
   std::cout << "Sprite sheet packing, animation playback, time reversal, and RelayMarket checks "
                "passed\n";
   return EXIT_SUCCESS;
}
catch (const std::exception& error)
{
   std::cerr << error.what() << '\n';
   return EXIT_FAILURE;
}
catch (...)
{
   std::cerr << "Unexpected exception\n";
   return EXIT_FAILURE;
}
