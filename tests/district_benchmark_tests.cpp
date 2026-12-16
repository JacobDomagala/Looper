#include "core/state_list.hpp"
#include "game/sprite_animation.hpp"
#include "renderer/sprite.hpp"
#include "renderer/types.hpp"
#include "renderer/vulkan_common.hpp"
#include "utils/file_manager.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_set>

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
TestAtlasFrameJsonAndPacking()
{
   const SpriteSheetFrame frame = {.columns = 8U, .rows = 16U, .frameIndex = 127U};
   const auto json = WriteAtlasFrame(frame);
   const auto restored = ReadAtlasFrame(json);
   Require(restored == frame, "Atlas frame must round-trip through JSON");

   const auto unpacked = UnpackSpriteSheetFrame(PackSpriteSheetFrame(restored));
   Require(unpacked == frame, "8x16 District atlas frame must round-trip through packing");

   const auto zeroDim = ReadAtlasFrame({{"columns", 0}, {"rows", 16}, {"frame", 5}});
   Require(!zeroDim.IsAtlas() && zeroDim.frameIndex == 0U,
           "Zero-dimension atlas frame must sanitize to non-atlas");

   const auto clamped = ReadAtlasFrame({{"columns", 8}, {"rows", 16}, {"frame", 999}});
   Require(clamped.columns == 8U && clamped.rows == 16U && clamped.frameIndex == 127U,
           "Out-of-range atlas frame index must clamp to last cell");

   const auto nonAtlas = ReadAtlasFrame({{"columns", 1}, {"rows", 1}, {"frame", 7}});
   Require(!nonAtlas.IsAtlas() && nonAtlas.frameIndex == 0U,
           "1x1 atlas frame must reset frame index to 0");

   Require(ResolveNormalMapPath("Relay/Environment/District_Albedo.png")
              == "Relay/Environment/District_Normal.png",
           "District_Albedo.png must auto-resolve to District_Normal.png");
}

void
TestStateListLazyAllocation()
{
   StateList< int32_t > list;
   Require(list.GetNumFrames() == 0, "Fresh StateList must start with 0 frames");
   Require(list.PeekLastState() == 0, "Empty StateList PeekLastState must return default value");
   Require(list.GetLastState() == 0, "Empty StateList GetLastState must return default value");

   for (int32_t i = 1; i <= 10; ++i)
   {
      list.PushState(i * 10);
   }
   Require(list.GetNumFrames() == 10, "StateList must track pushed frame count");
   Require(list.PeekLastState() == 100, "PeekLastState must return most recent state");

   for (int32_t i = 10; i >= 1; --i)
   {
      Require(list.GetLastState() == i * 10, "GetLastState must unwind in reverse LIFO order");
   }
   Require(list.GetNumFrames() == 0, "StateList count must return to 0 after full unwind");
}

void
TestRelayDistrictBenchmarkLevel()
{
   const auto levelPath = LEVELS_DIR / "RelayDistrictBenchmark.dgl";
   const auto editorPath = LEVELS_DIR / "RelayDistrictBenchmark.editor.dgl";
   Require(std::filesystem::exists(levelPath), "RelayDistrictBenchmark.dgl must exist");
   Require(std::filesystem::exists(editorPath), "RelayDistrictBenchmark.editor.dgl must exist");

   const auto levelJson = FileManager::LoadJsonFile(levelPath.string());
   const auto editorJson = FileManager::LoadJsonFile(editorPath.string());
   Require(editorJson.contains("GROUPS") && editorJson.at("GROUPS").is_array()
              && !editorJson.at("GROUPS").empty(),
           "Editor config must define editor groups");

   const auto& background = levelJson.at("BACKGROUND");
   const float worldWidth = background.at("size").at(0).get< float >();
   const float worldHeight = background.at("size").at(1).get< float >();
   Require(worldWidth == 32768.0f && worldHeight == 32768.0f,
           "RelayDistrictBenchmark must be 32768x32768");

   const auto& objects = levelJson.at("OBJECTS");
   const auto& enemies = levelJson.at("ENEMIES");
   const auto& player = levelJson.at("PLAYER");
   Require(objects.size() >= 20000U, "Benchmark map must contain at least 20,000 objects");
   Require(enemies.size() >= 60U, "Benchmark map must contain at least 60 patrolling enemies");

   std::unordered_set< std::string > uniqueTextures;
   std::set< uint32_t > usedDistrictFrames;
   std::set< std::string > usedRelayTextures;
   std::set< std::string > usedAnimCharacters;
   std::array< uint32_t, NUM_LAYERS > layerCounts = {};
   size_t animatedCount = 0;
   size_t emissiveCount = 0;

   auto const registerTexture = [&uniqueTextures](const std::string& texPath) {
      Require(std::filesystem::exists(IMAGES_DIR / texPath),
              "Referenced texture must exist on disk");
      uniqueTextures.insert(texPath);
      if (const auto normalPath = ResolveNormalMapPath(texPath); !normalPath.empty())
      {
         uniqueTextures.insert(normalPath);
      }
   };

   registerTexture(background.at("texture").get< std::string >());
   uniqueTextures.insert("white.png");

   auto const validateEntity = [&](const nlohmann::json& entry) {
      const float x = entry.at("position").at(0).get< float >();
      const float y = entry.at("position").at(1).get< float >();
      Require(x >= 0.0f && x < worldWidth && y >= 0.0f && y < worldHeight,
              "Entity position must stay within level boundaries");

      const auto layer = entry.at("render_layer").get< uint32_t >();
      Require(layer < NUM_LAYERS, "Render layer must be within valid range");
      layerCounts.at(layer)++;

      const auto tex = entry.at("texture").get< std::string >();
      registerTexture(tex);
      if (tex.starts_with("Relay/Albedo/"))
      {
         usedRelayTextures.insert(tex);
      }

      if (const auto atlasIt = entry.find("atlas_frame"); atlasIt != entry.end())
      {
         const auto frame = ReadAtlasFrame(*atlasIt);
         Require(frame.IsAtlas(), "Serialized atlas_frame must describe a valid atlas grid");
         Require(UnpackSpriteSheetFrame(PackSpriteSheetFrame(frame)) == frame,
                 "Atlas frame must pack/unpack losslessly");
         if (tex == "Relay/Environment/District_Albedo.png")
         {
            Require(frame.columns == 8U && frame.rows == 16U,
                    "District atlas entries must use 8x16 grid");
            usedDistrictFrames.insert(frame.frameIndex);
         }
      }

      if (const auto animIt = entry.find("sprite_animation"); animIt != entry.end())
      {
         const auto cfg = ReadSpriteAnimationConfig(*animIt);
         Require(cfg.enabled, "Benchmark sprite_animation entries must be enabled");
         const auto* animSet =
            SpriteAnimationLibrary::GetAnimationSet(cfg.sheetPath, cfg.character);
         Require(animSet != nullptr, "Animation character must exist in sequences.json");
         Require(animSet->GetClip(cfg.clip) != nullptr, "Animation clip must exist");
         registerTexture(animSet->albedoTexture);
         if (!animSet->normalTexture.empty()
             && std::filesystem::exists(IMAGES_DIR / animSet->normalTexture))
         {
            uniqueTextures.insert(animSet->normalTexture);
         }
         usedAnimCharacters.insert(cfg.character);
         ++animatedCount;
      }

      if (const auto lightIt = entry.find("lighting");
          lightIt != entry.end() && lightIt->value("emission_strength", 0.0f) > 0.0f)
      {
         ++emissiveCount;
      }
   };

   validateEntity(player);
   for (const auto& enemy : enemies)
   {
      validateEntity(enemy);
   }
   for (const auto& obj : objects)
   {
      validateEntity(obj);
   }

   // Verify every layer stays below MAX_SPRITES_PER_LAYER
   for (const auto count : layerCounts)
   {
      Require(count < MAX_SPRITES_PER_LAYER,
              "No render layer may exceed MAX_SPRITES_PER_LAYER");
   }

   // Verify total unique texture slots stay comfortably within MAX_NUM_TEXTURES (256)
   Require(uniqueTextures.size() < MAX_NUM_TEXTURES,
           "Total unique textures (diffuse + normal + animation) must fit in MAX_NUM_TEXTURES");

   // Verify 100% District atlas coverage (all 128 tiles)
   Require(usedDistrictFrames.size() == 128U,
           "Benchmark map must use all 128 District atlas tiles (0..127)");

   // Verify 100% classic Relay/Albedo coverage (all 59 textures)
   const auto albedoDir = std::filesystem::directory_iterator(IMAGES_DIR / "Relay" / "Albedo");
   const auto totalRelayAlbedoFiles = static_cast< size_t >(
      std::count_if(std::filesystem::begin(albedoDir), std::filesystem::end(albedoDir),
                    [](const std::filesystem::directory_entry& entry) {
                       return entry.is_regular_file() && entry.path().extension() == ".png";
                    }));
   Require(usedRelayTextures.size() == totalRelayAlbedoFiles,
           "Benchmark map must use 100% of assets/images/Relay/Albedo/*.png");

   // Verify 100% animated character coverage (all 9 characters)
   const auto allChars =
      SpriteAnimationLibrary::GetCharactersInSheet("Relay/Animation/sequences.json");
   Require(usedAnimCharacters.size() == allChars.size() && animatedCount >= 100U,
           "Benchmark map must animate all 9 characters with dense animated instances");
   Require(emissiveCount >= 100U, "Benchmark map must include dense Radiance Cascades lights");
}

} // namespace

int
main()
try
{
   TestAtlasFrameJsonAndPacking();
   TestStateListLazyAllocation();
   TestRelayDistrictBenchmarkLevel();
   std::cout << "district_benchmark_tests passed\n";
   return EXIT_SUCCESS;
}
catch (const std::exception& ex)
{
   std::cerr << "district_benchmark_tests failed: " << ex.what() << '\n';
   return EXIT_FAILURE;
}
