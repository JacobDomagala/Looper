#include "level.hpp"
#include "emitter_json.hpp"
#include "enemy.hpp"
#include "game.hpp"
#include "player.hpp"
#include "selection_picker.hpp"
#include "renderer/fog_of_war_json.hpp"
#include "renderer/lighting_json.hpp"
#include "renderer/renderer.hpp"
#include "renderer/sprite.hpp"
#include "renderer/texture.hpp"
#include "renderer/window/window.hpp"
#include "utils/file_manager.hpp"
#include "utils/profiler.hpp"
#include "utils/time/scoped_timer.hpp"
#include "utils/time/timer.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <numbers>
#include <set>
#include <utility>

namespace looper {
namespace {

void
CollectAnimationSetTextures(const SpriteAnimationSet* animSet,
                            std::vector< renderer::TextureLoadRequest >& requests)
{
   if (animSet == nullptr)
   {
      return;
   }

   if (!animSet->albedoTexture.empty())
   {
      requests.push_back(
         {.type = renderer::TextureType::DIFFUSE_MAP, .name = animSet->albedoTexture});
   }
   if (!animSet->normalTexture.empty()
       && std::filesystem::exists(IMAGES_DIR / animSet->normalTexture))
   {
      requests.push_back(
         {.type = renderer::TextureType::NORMAL_MAP, .name = animSet->normalTexture});
   }
   if (!animSet->heightTexture.empty()
       && std::filesystem::exists(IMAGES_DIR / animSet->heightTexture))
   {
      requests.push_back(
         {.type = renderer::TextureType::HEIGHT_MAP, .name = animSet->heightTexture});
   }
}

void
CollectCombatTexturesForWeapon(const std::string& rawCharacter, WeaponType weaponType,
                               std::vector< renderer::TextureLoadRequest >& requests)
{
   if (rawCharacter.empty())
   {
      return;
   }

   const auto baseCharacter = StripWeaponOrStateSuffix(rawCharacter);
   if (weaponType != WeaponType::NONE)
   {
      const auto armedChar = ResolveArmedAnimationCharacter(baseCharacter, weaponType);
      if (!armedChar.empty())
      {
         CollectAnimationSetTextures(
            SpriteAnimationLibrary::GetAnimationSet(ARMED_ANIMATION_SHEET, armedChar), requests);
      }
   }

   const auto deathChar = ResolveDeathAnimationCharacter(baseCharacter, weaponType);
   if (!deathChar.empty())
   {
      CollectAnimationSetTextures(
         SpriteAnimationLibrary::GetAnimationSet(COLLAPSE_ANIMATION_SHEET, deathChar), requests);
   }
}

void
CollectCombatTexturesForCharacter(const std::string& rawCharacter, bool loadAllWeapons,
                                  std::vector< renderer::TextureLoadRequest >& requests)
{
   if (rawCharacter.empty())
   {
      return;
   }

   const auto baseCharacter = StripWeaponOrStateSuffix(rawCharacter);
   if (loadAllWeapons)
   {
      for (const auto weaponType : {WeaponType::NONE, WeaponType::KESTREL, WeaponType::MASTIFF})
      {
         CollectCombatTexturesForWeapon(baseCharacter, weaponType, requests);
      }
   }
   else
   {
      CollectCombatTexturesForWeapon(baseCharacter, DefaultEnemyWeaponForCharacter(baseCharacter),
                                     requests);
   }
}

void
CollectEntityTextures(const nlohmann::json& entry,
                      std::vector< renderer::TextureLoadRequest >& requests)
{
   if (const auto texIt = entry.find("texture"); texIt != entry.end() && texIt->is_string())
   {
      const auto texName = texIt->get< std::string >();
      requests.push_back({.type = renderer::TextureType::DIFFUSE_MAP, .name = texName});
      if (const auto normalPath = renderer::ResolveNormalMapPath(texName); !normalPath.empty())
      {
         requests.push_back({.type = renderer::TextureType::NORMAL_MAP, .name = normalPath});
      }
      if (const auto heightPath = renderer::ResolveHeightMapPath(texName); !heightPath.empty())
      {
         requests.push_back({.type = renderer::TextureType::HEIGHT_MAP, .name = heightPath});
      }
   }

   if (const auto animIt = entry.find("sprite_animation"); animIt != entry.end())
   {
      const auto animConfig = ReadSpriteAnimationConfig(*animIt);
      if (animConfig.enabled)
      {
         CollectAnimationSetTextures(
            SpriteAnimationLibrary::GetAnimationSet(animConfig.sheetPath, animConfig.character),
            requests);
      }
   }
}

void
PreloadLevelTextures(const nlohmann::json& json, bool preloadCombatAssets)
{
   std::vector< renderer::TextureLoadRequest > requests;
   requests.push_back({.type = renderer::TextureType::DIFFUSE_MAP, .name = "white.png"});

   if (const auto bgIt = json.find("BACKGROUND"); bgIt != json.end() && bgIt->is_object())
   {
      CollectEntityTextures(*bgIt, requests);
   }
   if (const auto playerIt = json.find("PLAYER"); playerIt != json.end() && playerIt->is_object())
   {
      CollectEntityTextures(*playerIt, requests);
      if (preloadCombatAssets)
      {
         if (const auto animIt = playerIt->find("sprite_animation"); animIt != playerIt->end())
         {
            const auto animConfig = ReadSpriteAnimationConfig(*animIt);
            if (animConfig.enabled)
            {
               CollectCombatTexturesForCharacter(animConfig.character, true, requests);
            }
         }
      }
   }
   if (const auto enemiesIt = json.find("ENEMIES");
       enemiesIt != json.end() && enemiesIt->is_array())
   {
      std::set< std::pair< std::string, WeaponType > > enemyCombatSpecs;
      for (const auto& enemy : *enemiesIt)
      {
         if (enemy.is_object())
         {
            CollectEntityTextures(enemy, requests);
            if (preloadCombatAssets)
            {
               if (const auto animIt = enemy.find("sprite_animation"); animIt != enemy.end())
               {
                  const auto animConfig = ReadSpriteAnimationConfig(*animIt);
                  if (animConfig.enabled && !animConfig.character.empty())
                  {
                     WeaponType enemyWeapon =
                        DefaultEnemyWeaponForCharacter(StripWeaponOrStateSuffix(animConfig.character));
                     if (const auto weaponIt = enemy.find("weapon");
                         weaponIt != enemy.end() && weaponIt->is_string())
                     {
                        enemyWeapon = WeaponTypeFromName(weaponIt->get< std::string >());
                     }
                     enemyCombatSpecs.emplace(animConfig.character, enemyWeapon);
                  }
               }
            }
         }
      }

      for (const auto& [character, weaponType] : enemyCombatSpecs)
      {
         CollectCombatTexturesForWeapon(character, weaponType, requests);
      }
   }
   if (const auto objectsIt = json.find("OBJECTS");
       objectsIt != json.end() && objectsIt->is_array())
   {
      for (const auto& object : *objectsIt)
      {
         if (object.is_object())
         {
            CollectEntityTextures(object, requests);
         }
      }
   }

   if (preloadCombatAssets)
   {
      for (const auto* bloodName : {"BloodBurst", "BloodFan", "BloodSpray", "BloodPool"})
      {
         CollectAnimationSetTextures(
            SpriteAnimationLibrary::GetAnimationSet(BLOOD_ANIMATION_SHEET, bloodName), requests);
      }
      for (const auto* pickupName : {"Kestrel", "Mastiff"})
      {
         CollectAnimationSetTextures(
            SpriteAnimationLibrary::GetAnimationSet(PICKUP_ANIMATION_SHEET, pickupName), requests);
      }
      for (const auto* iconTex :
           {"Relay/Albedo/Kestrel_Albedo.png", "Relay/Albedo/Mastiff_Albedo.png"})
      {
         if (std::filesystem::exists(IMAGES_DIR / iconTex))
         {
            requests.push_back({.type = renderer::TextureType::DIFFUSE_MAP, .name = iconTex});
         }
      }
   }

   renderer::TextureLibrary::PreloadTextures(requests);
}

struct SmallObjectIdSet
{
   bool
   InsertIfAbsent(Object::ID id)
   {
      for (size_t i = 0; i < inlineCount_; ++i)
      {
         if (inlineIds_.at(i) == id)
         {
            return false;
         }
      }
      if (inlineCount_ < inlineIds_.size())
      {
         inlineIds_.at(inlineCount_++) = id;
         return true;
      }
      if (std::ranges::find(overflow_, id) != overflow_.end())
      {
         return false;
      }
      overflow_.push_back(id);
      return true;
   }

 private:
   std::array< Object::ID, 16 > inlineIds_ = {};
   size_t inlineCount_ = 0;
   std::vector< Object::ID > overflow_;
};

} // namespace

void
Level::Create(Application* context, const std::string& name, const glm::ivec2& size)
{
   SetLightingSettings({});
   SetFogOfWarSettings({});
   renderer::GetRenderData().fogOfWarPass.ResetExplored();
   name_ = name;
   levelSize_ = size;

   background_.SetLightingMaterial({
      .emissionColor = glm::vec3(1.0f),
      .emissionStrength = 0.0f,
      .opacity = 0.0f,
      .receivesLight = true,
   });
   background_.SetSpriteTextured(glm::vec3(static_cast< float >(levelSize_.x) / 2.0f,
                                           static_cast< float >(levelSize_.y) / 2.0f,
                                           renderer::LAYER_10),
                                 size, "white.png");

   contextPointer_ = context;
   pathFinder_.Initialize(this);
}

void
Level::Load(Application* context, const std::string& pathToLevel)
{
   const auto json = FileManager::LoadJsonFile(pathToLevel);
   SetLightingSettings(
      renderer::ReadLightingSettings(json.value("LIGHTING", nlohmann::json::object())));
   SetFogOfWarSettings(
      renderer::ReadFogOfWarSettings(json.value("FOG_OF_WAR", nlohmann::json::object())));
   renderer::GetRenderData().fogOfWarPass.ResetExplored();

   const bool isGameMode = context != nullptr && context->IsGame();
   PreloadLevelTextures(json, isGameMode);

   // BACKGROUND
   {
      const auto& background = json.at("BACKGROUND");
      const auto& backgroundTex = background.at("texture");
      const auto& size = background.at("size");

      LoadPremade(backgroundTex, glm::ivec2(size.at(0), size.at(1)));

      contextPointer_ = context;
   }

   // PATHFINDER
   {
      SCOPED_TIMER(fmt::format("Loading Pathfinder"));
      pathFinder_.Initialize(this);
   }

   // PLAYER
   {
      SCOPED_TIMER("Loading Player");

      const auto& player = json.at("PLAYER");
      const auto& position = player.at("position");
      const auto& size = player.at("size");
      const auto& texture = player.at("texture");
      // const auto weapons = json[key]["weapons"];
      const auto& name = player.at("name");

      player_.Setup(context, glm::vec2{position.at(0), position.at(1)},
                    glm::ivec2(size.at(0), size.at(1)), texture, name);
      player_.Rotate(player.at("rotation"));
      player_.editorGroup_ = player.at("editor_group");
      player_.GetSprite().SetLightingMaterial(
         renderer::ReadLightingMaterial(player.value("lighting", nlohmann::json::object()),
                                        player_.GetSprite().GetLightingMaterial()));
      player_.SetBlocksFov(player.value("blocks fov", false));
      if (const auto atlasIt = player.find("atlas_frame"); atlasIt != player.end())
      {
         player_.SetAtlasFrame(ReadAtlasFrame(*atlasIt));
      }
      if (const auto weaponsIt = player.find("weapons");
          weaponsIt != player.end() && weaponsIt->is_array())
      {
         std::vector< std::string > weaponNames;
         weaponNames.reserve(weaponsIt->size());
         for (const auto& entry : *weaponsIt)
         {
            if (entry.is_string())
            {
               weaponNames.push_back(entry.get< std::string >());
            }
         }
         player_.ConfigureWeapons(weaponNames);
      }
      if (const auto animIt = player.find("sprite_animation"); animIt != player.end())
      {
         player_.SetSpriteAnimation(ReadSpriteAnimationConfig(*animIt));
      }
      if (const auto emittersIt = player.find("emitters");
          emittersIt != player.end() && emittersIt->is_array())
      {
         std::vector< EmitterSpec > specs;
         specs.reserve(emittersIt->size());
         for (const auto& entry : *emittersIt)
         {
            if (entry.is_object())
            {
               specs.push_back(ReadEmitterSpec(entry, MakeDefaultAttachedLightSpec()));
            }
         }
         player_.SetEmitterSpecs(specs);
      }
      if (isGameMode)
      {
         player_.EquipArmedAnimation();
      }
      player_.SyncCollision();
   }

   // ENEMIES
   {
      const auto& enemies = json.at("ENEMIES");
      SCOPED_TIMER(fmt::format("Loading Enemies ({})", enemies.size()));
      // Reserve enough capacity upfront so large benchmark levels never reallocate
      enemies_.reserve(std::max< size_t >(enemies.size(), 100U));
      enemies_.resize(enemies.size());

      for (size_t i = 0; i < enemies.size(); ++i)
      {
         const auto& enemy = enemies.at(i);
         const auto& position = enemy.at("position");
         const auto& size = enemy.at("size");
         const auto& texture = enemy.at("texture");
         const auto& name = enemy.at("name");

         const auto animTypeStr = enemy.value("animation type", std::string("Reversable"));
         const auto animType = animTypeStr == "Loop" ? Animatable::ANIMATION_TYPE::LOOP
                                                     : Animatable::ANIMATION_TYPE::REVERSABLE;

         auto& object = enemies_.at(i);
         object.Setup(context, glm::vec2{position.at(0), position.at(1)},
                      glm::ivec2(size.at(0), size.at(1)), texture, std::vector< AnimationPoint >{},
                      animType);
         object.SetName(name);
         object.Rotate(enemy.at("rotation"));

         std::vector< AnimationPoint > keypointsPositions = {};
         if (const auto pointsIt = enemy.find("animate positions");
             pointsIt != enemy.end() && pointsIt->is_array())
         {
            keypointsPositions.reserve(pointsIt->size());
            std::ranges::transform(*pointsIt, std::back_inserter(keypointsPositions),
                                   [enemyID = object.GetID()](const auto& point) {
                                      return ReadAnimationPoint(point, enemyID);
                                   });
         }

         object.SetAnimationKeypoints(std::move(keypointsPositions));
         if (const auto startPtIt = enemy.find("start animation point");
             startPtIt != enemy.end() && startPtIt->is_object())
         {
            object.SetStartAnimationPoint(ReadAnimationPoint(*startPtIt, object.GetID()));
         }
         object.editorGroup_ = enemy.at("editor_group");
         object.GetSprite().SetLightingMaterial(
            renderer::ReadLightingMaterial(enemy.value("lighting", nlohmann::json::object()),
                                           object.GetSprite().GetLightingMaterial()));
         object.SetBlocksFov(enemy.value("blocks fov", false));
         if (const auto atlasIt = enemy.find("atlas_frame"); atlasIt != enemy.end())
         {
            object.SetAtlasFrame(ReadAtlasFrame(*atlasIt));
         }
         if (const auto animIt = enemy.find("sprite_animation"); animIt != enemy.end())
         {
            object.SetSpriteAnimation(ReadSpriteAnimationConfig(*animIt));
         }
         if (const auto emittersIt = enemy.find("emitters");
             emittersIt != enemy.end() && emittersIt->is_array())
         {
            std::vector< EmitterSpec > specs;
            specs.reserve(emittersIt->size());
            for (const auto& entry : *emittersIt)
            {
               if (entry.is_object())
               {
                  specs.push_back(ReadEmitterSpec(entry, MakeDefaultAttachedLightSpec()));
               }
            }
            object.SetEmitterSpecs(specs);
         }
         if (const auto weaponIt = enemy.find("weapon");
             weaponIt != enemy.end() && weaponIt->is_string())
         {
            object.EquipWeapon(WeaponTypeFromName(weaponIt->get< std::string >()));
         }
         else
         {
            object.EquipDefaultWeapon();
         }
         object.SetAnimationStartRotation(object.GetSprite().GetRotation()
                                          + object.GetForwardAngleOffset());
         object.SyncCollision();
      }
   }

   // OBJECTS
   {
      const auto& objects = json.at("OBJECTS");
      SCOPED_TIMER(fmt::format("Loading Objects ({})", objects.size()));
      // Reserve enough capacity upfront so large benchmark levels never reallocate
      objects_.reserve(std::max< size_t >(objects.size(), 10000U));
      objects_.resize(objects.size());
      for (size_t i = 0; i < objects.size(); ++i)
      {
         const auto& object = objects.at(i);
         const auto& position = object.at("position");
         const auto& size = object.at("size");
         const auto& texture = object.at("texture");
         const auto& name = object.at("name");

         auto& gameObject = objects_.at(i);
         gameObject.Setup(context, glm::vec2{position.at(0), position.at(1)},
                          glm::ivec2(size.at(0), size.at(1)), texture, ObjectType::OBJECT,
                          object.at("render_layer"), false);
         objectToIdx_[gameObject.GetID()] = i;
         gameObject.SetName(name);
         if (const auto rotation = object.at("rotation").get< float >(); rotation != 0.0f)
         {
            gameObject.Rotate(rotation);
         }
         gameObject.editorGroup_ = object.at("editor_group");
         gameObject.GetSprite().SetLightingMaterial(
            renderer::ReadLightingMaterial(object.value("lighting", nlohmann::json::object()),
                                           gameObject.GetSprite().GetLightingMaterial()));
         if (const auto atlasIt = object.find("atlas_frame"); atlasIt != object.end())
         {
            gameObject.SetAtlasFrame(ReadAtlasFrame(*atlasIt));
         }
         if (const auto animIt = object.find("sprite_animation"); animIt != object.end())
         {
            gameObject.SetSpriteAnimation(ReadSpriteAnimationConfig(*animIt));
         }
         if (const auto emittersIt = object.find("emitters");
             emittersIt != object.end() && emittersIt->is_array())
         {
            std::vector< EmitterSpec > specs;
            specs.reserve(emittersIt->size());
            for (const auto& entry : *emittersIt)
            {
               if (entry.is_object())
               {
                  specs.push_back(ReadEmitterSpec(entry, MakeDefaultAttachedLightSpec()));
               }
            }
            gameObject.SetEmitterSpecs(specs);
         }
         if (const auto animTypeIt = object.find("animation type");
             animTypeIt != object.end() && animTypeIt->is_string())
         {
            gameObject.SetAnimationType(animTypeIt->get< std::string >() == "Loop"
                                           ? Animatable::ANIMATION_TYPE::LOOP
                                           : Animatable::ANIMATION_TYPE::REVERSABLE);
         }
         if (const auto pointsIt = object.find("animate positions");
             pointsIt != object.end() && pointsIt->is_array())
         {
            std::vector< AnimationPoint > keypointsPositions = {};
            keypointsPositions.reserve(pointsIt->size());
            std::ranges::transform(*pointsIt, std::back_inserter(keypointsPositions),
                                   [objID = gameObject.GetID()](const auto& point) {
                                      return ReadAnimationPoint(point, objID);
                                   });
            gameObject.SetAnimationKeypoints(std::move(keypointsPositions));
         }
         if (const auto startPtIt = object.find("start animation point");
             startPtIt != object.end() && startPtIt->is_object())
         {
            gameObject.SetStartAnimationPoint(ReadAnimationPoint(*startPtIt, gameObject.GetID()));
         }
         gameObject.SetAnimationStartLocation(gameObject.GetPosition());
         gameObject.SetAnimationStartRotation(gameObject.GetSprite().GetRotation()
                                              + gameObject.GetForwardAngleOffset());
         gameObject.SetHasCollision(object.at("has collision"), false);
         gameObject.SetBlocksFov(object.value("blocks fov", false));
         gameObject.SyncCollision();
      }
   }

   // STANDALONE EMITTERS (optional for backward compatibility with existing levels)
   if (const auto emittersIt = json.find("EMITTERS");
       emittersIt != json.end() && emittersIt->is_array())
   {
      SCOPED_TIMER(fmt::format("Loading Emitters ({})", emittersIt->size()));
      emitters_.clear();
      emitterToIdx_.clear();
      emitters_.reserve(emittersIt->size());
      for (const auto& entry : *emittersIt)
      {
         if (!entry.is_object())
         {
            continue;
         }
         const auto data = ReadStandaloneEmitterData(entry);
         auto& emitter = emitters_.emplace_back(data.position, data.spec);
         emitter.Rotate(data.rotationRad);
         emitter.editorGroup_ = data.editorGroup;
         emitterToIdx_[emitter.GetID()] = emitters_.size() - 1U;
      }
   }

   if (isGameMode)
   {
      combatSystem_.Initialize(true);
      combatSystem_.ClearEventListeners();
      combatSystem_.AddEventListener(
         [this](const CombatEvent& event) { HandleCombatAudioEvent(event); });
   }
}

void
Level::Save(const std::string& pathToLevel)
{
   nlohmann::json json = {
      {"BACKGROUND", nlohmann::json::object()},
      {"PLAYER", nlohmann::json::object()},
   };
   json.emplace("LIGHTING", renderer::WriteLightingSettings(lighting_));
   json.emplace("FOG_OF_WAR", renderer::WriteFogOfWarSettings(fogOfWar_));

   // Serialize background
   json.at("BACKGROUND").emplace("texture", background_.GetTextureName());
   json.at("BACKGROUND")
      .emplace("size", nlohmann::json{background_.GetSize().x, background_.GetSize().y});

   // PLAYER
   json.at("PLAYER").emplace("name", player_.GetName());
   json.at("PLAYER").emplace("position",
                             nlohmann::json{player_.GetPosition().x, player_.GetPosition().y});
   json.at("PLAYER").emplace("rotation", player_.GetSprite().GetRotation());
   json.at("PLAYER").emplace("size", nlohmann::json{
                                        player_.GetSprite().GetOriginalSize().x,
                                        player_.GetSprite().GetOriginalSize().y,
                                     });
   json.at("PLAYER").emplace("texture", player_.GetBaseTextureName());
   json.at("PLAYER").emplace("weapons", player_.GetWeapons());
   json.at("PLAYER").emplace("render_layer", player_.GetSprite().GetRenderInfo().layer);
   json.at("PLAYER").emplace("editor_group", player_.editorGroup_);
   json.at("PLAYER").emplace(
      "lighting", renderer::WriteLightingMaterial(player_.GetSprite().GetLightingMaterial()));
   if (player_.GetBlocksFov())
   {
      json.at("PLAYER").emplace("blocks fov", true);
   }
   if (player_.HasAtlasFrame())
   {
      json.at("PLAYER").emplace("atlas_frame", WriteAtlasFrame(player_.GetAtlasFrame()));
   }
   if (const auto& playerAnim = player_.GetSpriteAnimationConfig();
       playerAnim.enabled || !playerAnim.sheetPath.empty())
   {
      json.at("PLAYER").emplace("sprite_animation", WriteSpriteAnimationConfig(playerAnim));
   }
   if (player_.HasAttachedEmitters())
   {
      nlohmann::json attachedJson = nlohmann::json::array();
      std::ranges::transform(player_.GetAttachedEmitters(), std::back_inserter(attachedJson),
                             [](const auto& emitter) {
                                return WriteEmitterSpec(emitter.GetSpec(), true);
                             });
      json.at("PLAYER").emplace("emitters", std::move(attachedJson));
   }


   // ENEMIES
   if (!enemies_.empty())
   {
      json.emplace("ENEMIES", nlohmann::json::array());
   }
   for (const auto& enemy : enemies_)
   {
      nlohmann::json enemyJson;

      enemyJson.emplace("name", enemy.GetName());
      enemyJson.emplace("position", nlohmann::json{enemy.GetPosition().x, enemy.GetPosition().y});
      enemyJson.emplace("size", nlohmann::json{
                                   enemy.GetSprite().GetOriginalSize().x,
                                   enemy.GetSprite().GetOriginalSize().y,
                                });
      enemyJson.emplace("rotation", enemy.GetSprite().GetRotation());
      enemyJson.emplace("texture", enemy.GetBaseTextureName());
      enemyJson.emplace("weapon", WeaponTypeToName(enemy.GetWeaponType()));
      enemyJson.emplace("render_layer", enemy.GetSprite().GetRenderInfo().layer);
      enemyJson.emplace("editor_group", enemy.editorGroup_);
      enemyJson.emplace("lighting",
                        renderer::WriteLightingMaterial(enemy.GetSprite().GetLightingMaterial()));
      if (enemy.GetBlocksFov())
      {
         enemyJson.emplace("blocks fov", true);
      }
      if (enemy.HasAtlasFrame())
      {
         enemyJson.emplace("atlas_frame", WriteAtlasFrame(enemy.GetAtlasFrame()));
      }
      if (const auto& enemyAnim = enemy.GetSpriteAnimationConfig();
          enemyAnim.enabled || !enemyAnim.sheetPath.empty())
      {
         enemyJson.emplace("sprite_animation", WriteSpriteAnimationConfig(enemyAnim));
      }
      if (enemy.HasAttachedEmitters())
      {
         nlohmann::json attachedJson = nlohmann::json::array();
         std::ranges::transform(enemy.GetAttachedEmitters(), std::back_inserter(attachedJson),
                                [](const auto& emitter) {
                                   return WriteEmitterSpec(emitter.GetSpec(), true);
                                });
         enemyJson.emplace("emitters", std::move(attachedJson));
      }

      enemyJson.emplace(
         "animation type",
         enemy.GetAnimationType() == Animatable::ANIMATION_TYPE::LOOP ? "Loop" : "Reversable");

      if (enemy.HasStartPointAnimation())
      {
         enemyJson.emplace("start animation point",
                           WriteAnimationPoint(enemy.GetStartAnimationPoint()));
      }

      const auto& keypoints = enemy.GetAnimationKeypoints();
      if (!keypoints.empty())
      {
         enemyJson.emplace("animate positions", nlohmann::json::array());
      }
      for (const auto& point : keypoints)
      {
         enemyJson.at("animate positions").emplace_back(WriteAnimationPoint(point));
      }

      json.at("ENEMIES").emplace_back(enemyJson);
   }

   // OBJECTS
   if (!objects_.empty())
   {
      json.emplace("OBJECTS", nlohmann::json::array());
   }
   for (const auto& object : objects_)
   {
      nlohmann::json objectJson;

      objectJson.emplace("name", object.GetName());
      objectJson.emplace("has collision", object.GetHasCollision());
      objectJson.emplace("blocks fov", object.GetBlocksFov());

      objectJson.emplace("position",
                         nlohmann::json{object.GetPosition().x, object.GetPosition().y});
      objectJson.emplace("size", nlohmann::json{
                                    object.GetSprite().GetOriginalSize().x,
                                    object.GetSprite().GetOriginalSize().y,
                                 });
      objectJson.emplace("rotation", object.GetSprite().GetRotation());
      objectJson.emplace("texture", object.GetBaseTextureName());
      objectJson.emplace("render_layer", object.GetSprite().GetRenderInfo().layer);
      objectJson.emplace("editor_group", object.editorGroup_);
      objectJson.emplace("lighting",
                         renderer::WriteLightingMaterial(object.GetSprite().GetLightingMaterial()));
      if (object.HasAtlasFrame())
      {
         objectJson.emplace("atlas_frame", WriteAtlasFrame(object.GetAtlasFrame()));
      }
      if (const auto& objectAnim = object.GetSpriteAnimationConfig();
          objectAnim.enabled || !objectAnim.sheetPath.empty())
      {
         objectJson.emplace("sprite_animation", WriteSpriteAnimationConfig(objectAnim));
      }
      if (object.HasAttachedEmitters())
      {
         nlohmann::json attachedJson = nlohmann::json::array();
         std::ranges::transform(object.GetAttachedEmitters(), std::back_inserter(attachedJson),
                                [](const auto& emitter) {
                                   return WriteEmitterSpec(emitter.GetSpec(), true);
                                });
         objectJson.emplace("emitters", std::move(attachedJson));
      }
      if (object.HasAnimation())
      {
         objectJson.emplace(
            "animation type",
            object.GetAnimationType() == Animatable::ANIMATION_TYPE::LOOP ? "Loop" : "Reversable");
         if (object.HasStartPointAnimation())
         {
            objectJson.emplace("start animation point",
                               WriteAnimationPoint(object.GetStartAnimationPoint()));
         }
         const auto& keypoints = object.GetAnimationKeypoints();
         if (!keypoints.empty())
         {
            objectJson.emplace("animate positions", nlohmann::json::array());
            for (const auto& point : keypoints)
            {
               objectJson.at("animate positions").emplace_back(WriteAnimationPoint(point));
            }
         }
      }

      json.at("OBJECTS").emplace_back(objectJson);
   }

   // EMITTERS
   if (!emitters_.empty())
   {
      nlohmann::json emittersJson = nlohmann::json::array();
      std::ranges::transform(emitters_, std::back_inserter(emittersJson), WriteStandaloneEmitter);
      json.emplace("EMITTERS", std::move(emittersJson));
   }

   FileManager::SaveJsonFile(pathToLevel, json);
}

const renderer::LightingSettings&
Level::GetLightingSettings() const
{
   return lighting_;
}

void
Level::SetLightingSettings(const renderer::LightingSettings& settings)
{
   lighting_ = renderer::SanitizeLighting(settings);
   renderer::GetRenderData().lighting = lighting_;
}

const renderer::FogOfWarSettings&
Level::GetFogOfWarSettings() const
{
   return fogOfWar_;
}

void
Level::SetFogOfWarSettings(const renderer::FogOfWarSettings& settings)
{
   fogOfWar_ = renderer::SanitizeFogOfWar(settings);
   renderer::GetRenderData().fogOfWar.settings = fogOfWar_;
}

bool
Level::IsPointInPlayerFOV(const glm::vec2& worldPoint) const
{
   if (!fogOfWar_.enabled)
   {
      return true;
   }

   const auto viewerPos = player_.GetCenteredPosition();
   if (!renderer::IsPointWithinFogRange(viewerPos, worldPoint, fogOfWar_))
   {
      return false;
   }

   const glm::vec2 pathVec = worldPoint - viewerPos;
   const float distance = glm::length(pathVec);
   if (distance < 4.0f || !pathFinder_.IsInitialized())
   {
      return true;
   }

   const auto isVisionBlocked = [this](const glm::vec2& pos) {
      if (!IsInLevelBoundaries(pos))
      {
         return true;
      }
      const auto tile = GetTileFromPosition(pos);
      if (!pathFinder_.IsValidTile(tile))
      {
         return true;
      }
      const auto& node = pathFinder_.GetNodeFromTile(tile);
      return std::ranges::any_of(node.objectsOnThisNode_, [this, &pos](Object::ID objectID) {
         if (objectID == player_.GetID())
         {
            return false;
         }
         const auto& object = GetGameObjectRef(objectID);
         return object.GetBlocksFov() && object.GetSprite().GetCollisionShape().IsPointOpaque(pos);
      });
   };

   constexpr float stepSize = 4.0f;
   const uint32_t numSteps =
      std::max< uint32_t >(1U, static_cast< uint32_t >(std::ceil(distance / stepSize)));
   for (uint32_t i = 1U; i < numSteps; ++i)
   {
      const float t = static_cast< float >(i) / static_cast< float >(numSteps);
      if (isVisionBlocked(viewerPos + (pathVec * t)))
      {
         return false;
      }
   }

   return true;
}

void
Level::UpdateFogOfWarVisibility(float dtSeconds, bool active)
{
   const bool hideEnemies = active && fogOfWar_.enabled && fogOfWar_.hideEnemiesOutsideFov;
   const float safeDt = (std::isfinite(dtSeconds) && dtSeconds > 0.0f) ? dtSeconds : 0.0f;
   constexpr float FADE_IN_SPEED = 14.0f;
   constexpr float FADE_OUT_SPEED = 9.0f;

   for (auto& enemy : enemies_)
   {
      auto& sprite = enemy.GetSprite();
      const float targetAlpha =
         (!hideEnemies || !enemy.IsAlive() || IsPointInPlayerFOV(enemy.GetCenteredPosition()))
            ? 1.0f
            : 0.0f;
      if (safeDt <= 0.0f)
      {
         sprite.SetRenderOpacityMultiplier(targetAlpha);
      }
      else
      {
         const float current = sprite.GetRenderOpacityMultiplier();
         const float speed = (targetAlpha > current) ? FADE_IN_SPEED : FADE_OUT_SPEED;
         const float maxStep = speed * safeDt;
         const float delta = targetAlpha - current;
         const float next = (std::abs(delta) <= maxStep)
                               ? targetAlpha
                               : (current + std::copysign(maxStep, delta));
         sprite.SetRenderOpacityMultiplier(next);
      }
   }
}

CombatSystem&
Level::GetCombatSystem()
{
   return combatSystem_;
}

const CombatSystem&
Level::GetCombatSystem() const
{
   return combatSystem_;
}

void
Level::Quit()
{
   StopAudio();
   combatSystem_.Shutdown();
   player_.ReleaseEmitterRenderResources();
   emitters_.clear();
   emitterToIdx_.clear();
   objects_.clear();
   objectToIdx_.clear();
   enemies_.clear();
}

void
Level::LockCamera()
{
   locked_ = true;
}


void
Level::UnlockCamera()
{
   locked_ = false;
}

bool
Level::IsCameraLocked() const
{
   return locked_;
}

glm::vec2
Level::GetLevelPosition() const
{
   return background_.GetPosition();
}

glm::ivec2
Level::GetSize() const
{
   return levelSize_;
}

uint32_t
Level::GetTileSize() const
{
   return tileWidth_;
}

size_t
Level::GetNumOfObjects() const
{
   return objects_.size() + enemies_.size() + emitters_.size() + 1 /* player */;
}

PathFinder&
Level::GetPathfinder()
{
   return pathFinder_;
}

const Player&
Level::GetPlayer() const
{
   return player_;
}

Player&
Level::GetPlayer()
{
   return player_;
}

Object::ID
Level::AddGameObject(ObjectType objectType, const glm::vec2& position)
{
   const auto defaultSize = glm::ivec2(128, 128);
   const auto defaultTexture = std::string("Default128.png");

   Object::ID newObject = Object::INVALID_ID;

   switch (objectType)
   {
      case ObjectType::ENEMY: {
         auto& newEnemy =
            enemies_.emplace_back(contextPointer_, position, defaultSize, defaultTexture,
                                  std::vector< AnimationPoint >{});
         newEnemy.EquipWeapon(WeaponType::KESTREL);

         newObject = newEnemy.GetID();
      }
      break;

      case ObjectType::PLAYER: {
         if (player_.GetID() == Object::INVALID_ID)
         {
            player_.Setup(contextPointer_, glm::vec3{position, 0.0f}, defaultSize, defaultTexture);
         }
         newObject = player_.GetID();
      }
      break;

      case ObjectType::OBJECT: {
         const auto& newObj = objects_.emplace_back(contextPointer_, position, defaultSize,
                                                    defaultTexture, ObjectType::OBJECT);
         newObject = newObj.GetID();
         objectToIdx_[newObject] = objects_.size() - 1;
      }
      break;

      case ObjectType::EMITTER: {
         newObject = AddEmitter(position);
      }
      break;

      default: {
      }
   }

   return newObject;
}

Object::ID
Level::AddEmitter(const glm::vec2& position, const EmitterSpec& spec)
{
   const auto& newEmitter = emitters_.emplace_back(position, spec);
   const auto id = newEmitter.GetID();
   emitterToIdx_[id] = emitters_.size() - 1U;
   return id;
}

Object::ID
Level::AddEmitterWithID(const glm::vec2& position, Object::ID forcedID, const EmitterSpec& spec)
{
   if (forcedID == Object::INVALID_ID)
   {
      return AddEmitter(position, spec);
   }

   auto& newEmitter = emitters_.emplace_back();
   newEmitter.SetupWithID(forcedID, position, spec);
   emitterToIdx_[forcedID] = emitters_.size() - 1U;
   return forcedID;
}

Object::ID
Level::AddGameObjectWithID(ObjectType objectType, const glm::vec2& position, Object::ID forcedID)
{
   if (forcedID == Object::INVALID_ID)
   {
      return AddGameObject(objectType, position);
   }

   const auto defaultSize = glm::ivec2(128, 128);
   const auto defaultTexture = std::string("Default128.png");

   switch (objectType)
   {
      case ObjectType::ENEMY: {
         auto& newEnemy = enemies_.emplace_back();
         newEnemy.Setup(contextPointer_, position, defaultSize, defaultTexture,
                        std::vector< AnimationPoint >{}, Animatable::ANIMATION_TYPE::REVERSABLE,
                        false);
         newEnemy.SetID(forcedID);
         newEnemy.GetStartAnimationPoint().m_parent = forcedID;
         newEnemy.SyncCollision();
         return forcedID;
      }

      case ObjectType::PLAYER: {
         if (player_.GetID() == Object::INVALID_ID)
         {
            player_.Setup(contextPointer_, glm::vec3{position, 0.0f}, defaultSize, defaultTexture);
            player_.SetID(forcedID);
            player_.GetStartAnimationPoint().m_parent = forcedID;
            player_.SyncCollision();
         }
         return player_.GetID();
      }

      case ObjectType::OBJECT: {
         auto& newObj = objects_.emplace_back();
         newObj.Setup(contextPointer_, position, defaultSize, defaultTexture, ObjectType::OBJECT, 2,
                      false);
         newObj.SetID(forcedID);
         newObj.GetStartAnimationPoint().m_parent = forcedID;
         objectToIdx_[forcedID] = objects_.size() - 1;
         newObj.SyncCollision();
         return forcedID;
      }

      case ObjectType::EMITTER: {
         return AddEmitterWithID(position, forcedID);
      }

      default: {
         return Object::INVALID_ID;
      }
   }
}

bool
Level::HasObject(Object::ID id) const
{
   switch (Object::GetTypeFromID(id))
   {
      case ObjectType::OBJECT: {
         return objectToIdx_.contains(id);
      }
      case ObjectType::ENEMY: {
         return std::ranges::any_of(enemies_,
                                    [id](const auto& enemy) { return enemy.GetID() == id; });
      }
      case ObjectType::PLAYER: {
         return player_.GetID() == id;
      }
      case ObjectType::EMITTER: {
         return emitterToIdx_.contains(id);
      }
      default: {
         return false;
      }
   }
}

std::vector< Tile >
Level::GameObjectMoved(const std::array< glm::vec2, 4 >& box,
                       const std::vector< Tile >& currentTiles, Object::ID objectID,
                       bool hasCollision)
{
   auto newTiles = GetTilesFromBoundingBox(box);

   if (pathFinder_.IsInitialized() && newTiles != currentTiles)
   {
      FreeNodes(objectID, currentTiles, hasCollision);
      OccupyNodes(objectID, newTiles, hasCollision);
   }

   return newTiles;
}

RasterizedTileSet
Level::UpdateObjectCollision(const SpriteCollisionShape& shape,
                             const std::vector< Tile >& currentBoundingTiles,
                             const std::vector< Tile >& currentSolidTiles, Object::ID objectID,
                             bool hasCollision)
{
   if (!pathFinder_.IsInitialized())
   {
      return {};
   }

   auto updated = RasterizeSpriteTiles(shape, tileWidth_, pathFinder_.GetGridWidth(),
                                       pathFinder_.GetGridHeight(), hasCollision);

   if (updated.boundingTiles != currentBoundingTiles)
   {
      for (const auto& tileID : currentBoundingTiles)
      {
         pathFinder_.SetObjectOffNode(tileID, objectID);
      }
      for (const auto& tileID : updated.boundingTiles)
      {
         pathFinder_.SetObjectOnNode(tileID, objectID);
      }
   }

   if (updated.solidTiles != currentSolidTiles)
   {
      for (const auto& tileID : currentSolidTiles)
      {
         pathFinder_.SetNodeFreed(tileID, objectID);
      }
      for (const auto& tileID : updated.solidTiles)
      {
         pathFinder_.SetNodeOccupied(tileID, objectID);
      }
   }

   return updated;
}

void
Level::FreeObjectTiles(Object::ID objectID, const std::vector< Tile >& boundingTiles,
                       const std::vector< Tile >& solidTiles)
{
   if (!pathFinder_.IsInitialized())
   {
      return;
   }

   for (const auto& tileID : solidTiles)
   {
      pathFinder_.SetNodeFreed(tileID, objectID);
   }
   for (const auto& tileID : boundingTiles)
   {
      pathFinder_.SetObjectOffNode(tileID, objectID);
   }
}

void
Level::FreeNodes(Object::ID object, const std::vector< Tile >& nodes, bool hasCollision)
{
   if (pathFinder_.IsInitialized())
   {
      for (const auto& tileID : nodes)
      {
         if (hasCollision)
         {
            pathFinder_.SetNodeFreed(tileID, object);
         }

         pathFinder_.SetObjectOffNode(tileID, object);
      }
   }
}

void
Level::OccupyNodes(Object::ID object, const std::vector< Tile >& nodes, bool hasCollision)
{
   if (pathFinder_.IsInitialized())
   {
      for (const auto& tileID : nodes)
      {
         if (hasCollision)
         {
            pathFinder_.SetNodeOccupied(tileID, object);
         }

         pathFinder_.SetObjectOnNode(tileID, object);
      }
   }
}

std::vector< Tile >
Level::GetTilesFromBoundingBox(const std::array< glm::vec2, 4 >& box) const
{
   std::set< Tile > ret;

   auto const insertToVec = [&ret](const std::vector< Tile >& tiles) {
      ret.insert(tiles.begin(), tiles.end());
   };

   // Standard Rect
   insertToVec(GetTilesAlongTheLine(box.at(0), box.at(3)));
   insertToVec(GetTilesAlongTheLine(box.at(3), box.at(2)));
   insertToVec(GetTilesAlongTheLine(box.at(2), box.at(1)));
   insertToVec(GetTilesAlongTheLine(box.at(1), box.at(0)));

   // Diagonals for inside nodes
   insertToVec(GetTilesAlongTheLine(box.at(0), box.at(2)));
   insertToVec(GetTilesAlongTheLine(box.at(1), box.at(3)));

   return std::vector< Tile >{ret.begin(), ret.end()};
}

std::vector< Tile >
Level::GetTilesFromRectangle(const std::array< glm::vec2, 4 >& rect) const
{
   std::vector< Tile > tiles;
   if (!pathFinder_.IsInitialized())
   {
      return tiles;
   }

   const int32_t maxTileX = pathFinder_.GetGridWidth() - 1;
   const int32_t maxTileY = pathFinder_.GetGridHeight() - 1;
   const auto tileF = static_cast< float >(tileWidth_);

   glm::vec2 rectMin = rect.at(0);
   glm::vec2 rectMax = rect.at(0);
   for (size_t i = 1; i < rect.size(); ++i)
   {
      rectMin = glm::min(rectMin, rect.at(i));
      rectMax = glm::max(rectMax, rect.at(i));
   }

   const int32_t minX = std::clamp(static_cast< int32_t >(std::floor(rectMin.x / tileF)), 0,
                                   maxTileX);
   const int32_t maxX = std::clamp(static_cast< int32_t >(std::floor(rectMax.x / tileF)), 0,
                                   maxTileX);
   const int32_t minY = std::clamp(static_cast< int32_t >(std::floor(rectMin.y / tileF)), 0,
                                   maxTileY);
   const int32_t maxY = std::clamp(static_cast< int32_t >(std::floor(rectMax.y / tileF)), 0,
                                   maxTileY);

   tiles.reserve(static_cast< size_t >(maxX - minX + 1) * static_cast< size_t >(maxY - minY + 1));
   for (int32_t y = minY; y <= maxY; ++y)
   {
      for (int32_t x = minX; x <= maxX; ++x)
      {
         tiles.emplace_back(x, y);
      }
   }

   return tiles;
}

Tile
Level::GetTileFromPosition(const glm::vec2& local) const
{
   if (!IsInLevelBoundaries(local))
   {
      return INVALID_TILE;
   }

   const auto tileF = static_cast< float >(tileWidth_);
   const auto w = static_cast< int32_t >(std::floor(local.x / tileF));
   const auto h = static_cast< int32_t >(std::floor(local.y / tileF));

   if (pathFinder_.IsInitialized())
   {
      return {std::clamp(w, 0, pathFinder_.GetGridWidth() - 1),
              std::clamp(h, 0, pathFinder_.GetGridHeight() - 1)};
   }

   return {w, h};
}

bool
Level::IsInLevelBoundaries(const glm::vec2& position) const
{
   return position.x >= 0 && position.x < static_cast< float >(levelSize_.x) && position.y >= 0
          && position.y < static_cast< float >(levelSize_.y);
}

bool
Level::IsPointBlocked(const glm::vec2& position) const
{
   if (!IsInLevelBoundaries(position))
   {
      return true;
   }
   if (!pathFinder_.IsInitialized())
   {
      return false;
   }

   const auto tile = GetTileFromPosition(position);
   if (!pathFinder_.IsValidTile(tile))
   {
      return true;
   }

   const auto& node = pathFinder_.GetNodeFromTile(tile);
   if (!node.occupied_)
   {
      return false;
   }

   return std::ranges::any_of(node.objectsOccupyingThisNode_, [this, &position](Object::ID objectID) {
      const auto& object = GetGameObjectRef(objectID);
      return object.GetHasCollision()
             && object.GetSprite().GetCollisionShape().IsPointOpaque(position);
   });
}

bool
Level::IsCircleBlocked(const glm::vec2& center, float radius) const
{
   if (radius <= 0.0f)
   {
      return IsPointBlocked(center);
   }
   if (!IsInLevelBoundaries(center))
   {
      return true;
   }
   if (!pathFinder_.IsInitialized())
   {
      return false;
   }

   const auto tileF = static_cast< float >(tileWidth_);
   const int32_t maxTileX = pathFinder_.GetGridWidth() - 1;
   const int32_t maxTileY = pathFinder_.GetGridHeight() - 1;
   const int32_t minX =
      std::clamp(static_cast< int32_t >(std::floor((center.x - radius) / tileF)), 0, maxTileX);
   const int32_t maxX =
      std::clamp(static_cast< int32_t >(std::floor((center.x + radius) / tileF)), 0, maxTileX);
   const int32_t minY =
      std::clamp(static_cast< int32_t >(std::floor((center.y - radius) / tileF)), 0, maxTileY);
   const int32_t maxY =
      std::clamp(static_cast< int32_t >(std::floor((center.y + radius) / tileF)), 0, maxTileY);

   SmallObjectIdSet tested;
   for (int32_t ty = minY; ty <= maxY; ++ty)
   {
      for (int32_t tx = minX; tx <= maxX; ++tx)
      {
         const auto& node = pathFinder_.GetNodeFromTile({tx, ty});
         if (!node.occupied_)
         {
            continue;
         }

         for (const auto objectID : node.objectsOccupyingThisNode_)
         {
            if (!tested.InsertIfAbsent(objectID))
            {
               continue;
            }

            const auto& object = GetGameObjectRef(objectID);
            if (object.GetHasCollision()
                && object.GetSprite().GetCollisionShape().OverlapsCircleOpaque(center, radius))
            {
               return true;
            }
         }
      }
   }

   return false;
}

bool
Level::IsShapeBlocked(const SpriteCollisionShape& shape, Object::ID ignoreObjectID) const
{
   if (!IsInLevelBoundaries(shape.position))
   {
      return true;
   }
   if (!shape.IsValid() || !pathFinder_.IsInitialized())
   {
      return false;
   }

   const auto [worldMin, worldMax] = shape.GetWorldAabb();
   const auto tileF = static_cast< float >(tileWidth_);
   const int32_t maxTileX = pathFinder_.GetGridWidth() - 1;
   const int32_t maxTileY = pathFinder_.GetGridHeight() - 1;
   const int32_t minX =
      std::clamp(static_cast< int32_t >(std::floor(worldMin.x / tileF)), 0, maxTileX);
   const int32_t maxX =
      std::clamp(static_cast< int32_t >(std::floor(worldMax.x / tileF)), 0, maxTileX);
   const int32_t minY =
      std::clamp(static_cast< int32_t >(std::floor(worldMin.y / tileF)), 0, maxTileY);
   const int32_t maxY =
      std::clamp(static_cast< int32_t >(std::floor(worldMax.y / tileF)), 0, maxTileY);

   SmallObjectIdSet tested;
   for (int32_t ty = minY; ty <= maxY; ++ty)
   {
      for (int32_t tx = minX; tx <= maxX; ++tx)
      {
         const auto& node = pathFinder_.GetNodeFromTile({tx, ty});
         if (!node.occupied_)
         {
            continue;
         }

         for (const auto objectID : node.objectsOccupyingThisNode_)
         {
            if (objectID == ignoreObjectID || !tested.InsertIfAbsent(objectID))
            {
               continue;
            }

            const auto& object = GetGameObjectRef(objectID);
            if (object.GetHasCollision()
                && DoShapesOverlapOpaque(shape, object.GetSprite().GetCollisionShape()))
            {
               return true;
            }
         }
      }
   }

   return false;
}

std::optional< glm::vec2 >
Level::FindNearestFreePosition(const SpriteCollisionShape& shape, Object::ID ignoreObjectID,
                               float maxDistance) const
{
   if (!IsShapeBlocked(shape, ignoreObjectID))
   {
      return shape.position;
   }

   constexpr uint32_t numDirections = 16U;
   static constexpr std::array< float, 9 > probeRadii = {1.0f, 2.0f,  4.0f,  6.0f, 8.0f,
                                                         12.0f, 16.0f, 24.0f, 32.0f};

   float prevRadius = 0.0f;
   for (const float rawRadius : probeRadii)
   {
      const float radius = std::min(rawRadius, maxDistance);
      if (radius <= prevRadius)
      {
         continue;
      }

      for (uint32_t d = 0; d < numDirections; ++d)
      {
         const float theta = (static_cast< float >(d) * 2.0f * std::numbers::pi_v< float >)
                             / static_cast< float >(numDirections);
         const glm::vec2 dir{std::cos(theta), std::sin(theta)};

         auto probe = shape;
         probe.position = shape.position + (dir * radius);
         if (!IsShapeBlocked(probe, ignoreObjectID))
         {
            // Refine along this escape ray for flush contact with zero unnecessary gap.
            float lo = prevRadius;
            float hi = radius;
            for (int32_t iter = 0; iter < 5; ++iter)
            {
               const float mid = 0.5f * (lo + hi);
               probe.position = shape.position + (dir * mid);
               if (IsShapeBlocked(probe, ignoreObjectID))
               {
                  lo = mid;
               }
               else
               {
                  hi = mid;
               }
            }
            return shape.position + (dir * hi);
         }
      }

      prevRadius = radius;
      if (radius >= maxDistance)
      {
         break;
      }
   }

   return std::nullopt;
}

bool
DoesBoxOverlapOccupiedCells(const PathFinder& pathFinder, const glm::ivec2& levelSize,
                            uint32_t tileSize, const glm::vec2& center, const glm::vec2& size,
                            float angle)
{
   const auto inBounds = [&levelSize](const glm::vec2& pos) {
      return pos.x >= 0.0f && pos.x < static_cast< float >(levelSize.x) && pos.y >= 0.0f
             && pos.y < static_cast< float >(levelSize.y);
   };

   if (size.x <= 0.0f || size.y <= 0.0f)
   {
      return !inBounds(center);
   }

   const SpriteCollisionShape boxShape = {
      .position = center,
      .size = size,
      .angle = angle,
      .uvRect = {0.0f, 0.0f, 1.0f, 1.0f},
      .alpha = 1.0f,
      .alphaMask = nullptr,
   };

   const auto [worldMin, worldMax] = boxShape.GetWorldAabb();
   if (!inBounds(worldMin) || !inBounds(worldMax))
   {
      return true;
   }

   if (!pathFinder.IsInitialized() || tileSize == 0U)
   {
      return false;
   }

   const auto tileF = static_cast< float >(tileSize);
   const int32_t maxTileX = pathFinder.GetGridWidth() - 1;
   const int32_t maxTileY = pathFinder.GetGridHeight() - 1;
   const int32_t minX =
      std::clamp(static_cast< int32_t >(std::floor(worldMin.x / tileF)), 0, maxTileX);
   const int32_t maxX =
      std::clamp(static_cast< int32_t >(std::floor(worldMax.x / tileF)), 0, maxTileX);
   const int32_t minY =
      std::clamp(static_cast< int32_t >(std::floor(worldMin.y / tileF)), 0, maxTileY);
   const int32_t maxY =
      std::clamp(static_cast< int32_t >(std::floor(worldMax.y / tileF)), 0, maxTileY);

   for (int32_t ty = minY; ty <= maxY; ++ty)
   {
      const float y0 = static_cast< float >(ty) * tileF;
      const float y1 = y0 + tileF;
      for (int32_t tx = minX; tx <= maxX; ++tx)
      {
         const auto& node = pathFinder.GetNodeFromTile({tx, ty});
         if (!node.occupied_)
         {
            continue;
         }

         const float x0 = static_cast< float >(tx) * tileF;
         const float x1 = x0 + tileF;
         if (boxShape.OverlapsAabb({x0, y0}, {x1, y1}))
         {
            return true;
         }
      }
   }

   return false;
}

std::optional< FallenBodyPlacement >
FindFreeFallenBodyPlacementOnGrid(const PathFinder& pathFinder, const glm::ivec2& levelSize,
                                  uint32_t tileSize, const glm::vec2& origin,
                                  const glm::vec2& bodyBoxSize, float preferredAngle,
                                  float maxSearchRadius)
{
   static constexpr std::array< float, 8 > angleOffsets = {
      0.0f,
      std::numbers::pi_v< float > * 0.25f,
      -std::numbers::pi_v< float > * 0.25f,
      std::numbers::pi_v< float > * 0.5f,
      -std::numbers::pi_v< float > * 0.5f,
      std::numbers::pi_v< float > * 0.75f,
      -std::numbers::pi_v< float > * 0.75f,
      std::numbers::pi_v< float >,
   };

   const auto normalizeAngle = [](float angle) {
      return std::remainder(angle, 2.0f * std::numbers::pi_v< float >);
   };

   // 1. Try staying right at the death spot first (preferred angle, then rotated angles).
   for (const float offset : angleOffsets)
   {
      const float candidateAngle = normalizeAngle(preferredAngle + offset);
      if (!DoesBoxOverlapOccupiedCells(pathFinder, levelSize, tileSize, origin, bodyBoxSize,
                                       candidateAngle))
      {
         return FallenBodyPlacement{.position = origin, .angle = candidateAngle};
      }
   }

   // 2. Expand outward in concentric rings, prioritizing minimal shift and minimal rotation.
   constexpr uint32_t numDirections = 16U;
   static constexpr std::array< float, 11 > probeRadii = {16.0f,  32.0f,  48.0f,  64.0f,
                                                          80.0f,  96.0f,  128.0f, 160.0f,
                                                          192.0f, 224.0f, 256.0f};

   float prevRadius = 0.0f;
   for (const float rawRadius : probeRadii)
   {
      const float radius = std::min(rawRadius, maxSearchRadius);
      if (radius <= prevRadius)
      {
         continue;
      }

      for (const float offset : angleOffsets)
      {
         const float candidateAngle = normalizeAngle(preferredAngle + offset);
         for (uint32_t d = 0; d < numDirections; ++d)
         {
            const float theta = (static_cast< float >(d) * 2.0f * std::numbers::pi_v< float >)
                                / static_cast< float >(numDirections);
            const glm::vec2 dir{std::cos(theta), std::sin(theta)};
            const glm::vec2 candidatePos = origin + (dir * radius);

            if (!DoesBoxOverlapOccupiedCells(pathFinder, levelSize, tileSize, candidatePos,
                                             bodyBoxSize, candidateAngle))
            {
               // Refine radially so the body sits as close to the death point as possible
               // while keeping its bounding box completely clear of every occupied cell.
               float lo = prevRadius;
               float hi = radius;
               for (int32_t iter = 0; iter < 4; ++iter)
               {
                  const float mid = 0.5f * (lo + hi);
                  if (DoesBoxOverlapOccupiedCells(pathFinder, levelSize, tileSize,
                                                  origin + (dir * mid), bodyBoxSize,
                                                  candidateAngle))
                  {
                     lo = mid;
                  }
                  else
                  {
                     hi = mid;
                  }
               }
               return FallenBodyPlacement{
                  .position = origin + (dir * hi),
                  .angle = candidateAngle,
               };
            }
         }
      }

      prevRadius = radius;
      if (radius >= maxSearchRadius)
      {
         break;
      }
   }

   return std::nullopt;
}

bool
Level::DoesBoxOverlapOccupiedCell(const glm::vec2& center, const glm::vec2& size, float angle) const
{
   return DoesBoxOverlapOccupiedCells(pathFinder_, levelSize_, tileWidth_, center, size, angle);
}

std::optional< FallenBodyPlacement >
Level::FindFreeFallenBodyPlacement(const glm::vec2& origin, const glm::vec2& bodyBoxSize,
                                   float preferredAngle, float maxSearchRadius) const
{
   return FindFreeFallenBodyPlacementOnGrid(pathFinder_, levelSize_, tileWidth_, origin,
                                            bodyBoxSize, preferredAngle, maxSearchRadius);
}

glm::vec2
Level::GetCollidedPosition(const glm::vec2& fromPos, const glm::vec2& toPos, float collisionRadius)
{
   const auto clampToLevel = [this](const glm::vec2& pos) {
      return glm::clamp(pos, glm::vec2{0.0f, 0.0f},
                        glm::max(glm::vec2{0.0f, 0.0f}, static_cast< glm::vec2 >(levelSize_ - 1)));
   };

   float effectiveRadius = std::max(collisionRadius, 0.0f);
   if (effectiveRadius > 0.0f && IsCircleBlocked(fromPos, effectiveRadius))
   {
      // Allow escaping if already overlapping a solid edge (e.g., level spawn near a wall).
      if (!IsCircleBlocked(toPos, effectiveRadius))
      {
         return clampToLevel(toPos);
      }
      if (!IsPointBlocked(fromPos))
      {
         effectiveRadius = 0.0f;
      }
   }

   const auto sweepSegment = [this](const glm::vec2& start, const glm::vec2& end, float radius) {
      const glm::vec2 delta = end - start;
      const float distance = glm::length(delta);
      if (distance < 1e-4f)
      {
         return start;
      }

      const float stepSize = std::clamp(radius > 0.0f ? radius * 0.25f : 2.0f, 1.0f, 4.0f);
      const uint32_t numSteps = std::max< uint32_t >(1U, static_cast< uint32_t >(
                                                            std::ceil(distance / stepSize)));

      glm::vec2 lastFree = start;
      for (uint32_t i = 1; i <= numSteps; ++i)
      {
         const float t = static_cast< float >(i) / static_cast< float >(numSteps);
         const glm::vec2 candidate = start + (delta * t);
         if (IsCircleBlocked(candidate, radius))
         {
            break;
         }
         lastFree = candidate;
      }
      return lastFree;
   };

   glm::vec2 resolved = sweepSegment(fromPos, toPos, effectiveRadius);

   // Smooth axis-separated wall sliding when diagonal/angled movement hits an obstacle.
   if (glm::length(toPos - resolved) > 1e-3f)
   {
      const glm::vec2 slideX = sweepSegment(resolved, {toPos.x, resolved.y}, effectiveRadius);
      resolved = sweepSegment(slideX, {slideX.x, toPos.y}, effectiveRadius);
   }

   return clampToLevel(resolved);
}

glm::vec2
Level::GetCollidedPosition(const SpriteCollisionShape& movingShape, const glm::vec2& toPos,
                           Object::ID ignoreObjectID)
{
   if (!movingShape.IsValid())
   {
      return GetCollidedPosition(movingShape.position, toPos, 0.0f);
   }

   const auto clampToLevel = [this](const glm::vec2& pos) {
      return glm::clamp(pos, glm::vec2{0.0f, 0.0f},
                        glm::max(glm::vec2{0.0f, 0.0f}, static_cast< glm::vec2 >(levelSize_ - 1)));
   };

   const auto isBlockedAt = [this, &movingShape, ignoreObjectID](const glm::vec2& pos) {
      auto candidate = movingShape;
      candidate.position = pos;
      return IsShapeBlocked(candidate, ignoreObjectID);
   };

   glm::vec2 startPos = movingShape.position;
   if (isBlockedAt(startPos))
   {
      // If rotation or animation pushed a limb slightly into a wall, depenetrate first so the
      // player never gets stuck.
      if (const auto freePos = FindNearestFreePosition(movingShape, ignoreObjectID, 24.0f);
          freePos.has_value())
      {
         startPos = *freePos;
      }
      else if (!isBlockedAt(toPos))
      {
         return clampToLevel(toPos);
      }
      else
      {
         return GetCollidedPosition(movingShape.position, toPos, 0.0f);
      }
   }

   const auto sweepSegment = [&isBlockedAt](const glm::vec2& start, const glm::vec2& end) {
      const glm::vec2 delta = end - start;
      const float distance = glm::length(delta);
      if (distance < 1e-4f)
      {
         return start;
      }

      constexpr float stepSize = 2.0f;
      const uint32_t numSteps =
         std::max< uint32_t >(1U, static_cast< uint32_t >(std::ceil(distance / stepSize)));

      float lastFreeT = 0.0f;
      for (uint32_t i = 1; i <= numSteps; ++i)
      {
         const float curT = static_cast< float >(i) / static_cast< float >(numSteps);
         if (isBlockedAt(start + (delta * curT)))
         {
            // Sub-pixel binary search so textures stick flush with zero visible gap or overlap.
            float lo = lastFreeT;
            float hi = curT;
            for (int32_t iter = 0; iter < 5; ++iter)
            {
               const float mid = 0.5f * (lo + hi);
               if (isBlockedAt(start + (delta * mid)))
               {
                  hi = mid;
               }
               else
               {
                  lo = mid;
               }
            }
            return start + (delta * lo);
         }
         lastFreeT = curT;
      }

      return end;
   };

   glm::vec2 resolved = sweepSegment(startPos, toPos);

   // Smooth axis-separated wall sliding while staying flush against the obstacle texture.
   if (glm::length(toPos - resolved) > 1e-3f)
   {
      const glm::vec2 slideX = sweepSegment(resolved, {toPos.x, resolved.y});
      resolved = sweepSegment(slideX, {slideX.x, toPos.y});
   }

   return clampToLevel(resolved);
}

bool
Level::CheckCollisionAlongTheLine(const glm::vec2& fromPos, const glm::vec2& toPos) const
{
   const glm::vec2 pathVec = toPos - fromPos;
   const float distance = glm::length(pathVec);
   if (distance < 1e-4f)
   {
      return !IsPointBlocked(fromPos);
   }

   constexpr float stepSize = 4.0f;
   const uint32_t numSteps =
      std::max< uint32_t >(1U, static_cast< uint32_t >(std::ceil(distance / stepSize)));

   for (uint32_t i = 0; i <= numSteps; ++i)
   {
      const float t = static_cast< float >(i) / static_cast< float >(numSteps);
      const glm::vec2 curPos = fromPos + (pathVec * t);
      if (IsPointBlocked(curPos))
      {
         return false;
      }
   }

   return true;
}

bool
Level::RaycastSolid(const glm::vec2& fromPos, const glm::vec2& toPos, glm::vec2& hitPosition,
                    float& hitT) const
{
   const glm::vec2 delta = toPos - fromPos;
   const float distance = glm::length(delta);
   if (distance < 1e-4f)
   {
      if (IsPointBlocked(fromPos))
      {
         hitPosition = fromPos;
         hitT = 0.0f;
         return true;
      }
      return false;
   }

   if (IsPointBlocked(fromPos))
   {
      hitPosition = fromPos;
      hitT = 0.0f;
      return true;
   }

   constexpr float stepSize = 2.0f;
   const uint32_t numSteps =
      std::max< uint32_t >(1U, static_cast< uint32_t >(std::ceil(distance / stepSize)));

   float prevT = 0.0f;
   for (uint32_t i = 1U; i <= numSteps; ++i)
   {
      const float curT = static_cast< float >(i) / static_cast< float >(numSteps);
      if (IsPointBlocked(fromPos + (delta * curT)))
      {
         float lo = prevT;
         float hi = curT;
         for (int32_t iter = 0; iter < 5; ++iter)
         {
            const float mid = 0.5f * (lo + hi);
            if (IsPointBlocked(fromPos + (delta * mid)))
            {
               hi = mid;
            }
            else
            {
               lo = mid;
            }
         }
         hitT = hi;
         hitPosition = fromPos + (delta * hi);
         return true;
      }
      prevT = curT;
   }

   return false;
}

std::vector< Tile >
Level::GetTilesAlongTheLine(const glm::vec2& fromPos, const glm::vec2& toPos) const
{
   std::set< Tile > tiles;

   const float length = glm::length(toPos - fromPos);
   const float stepLength = std::max(1.0f, static_cast< float >(tileWidth_) * 0.5f);
   const uint32_t numSteps =
      std::max< uint32_t >(1U, static_cast< uint32_t >(std::ceil(length / stepLength)));

   for (uint32_t i = 0; i <= numSteps; ++i)
   {
      const float t = static_cast< float >(i) / static_cast< float >(numSteps);
      const auto tile = GetTileFromPosition(fromPos + ((toPos - fromPos) * t));
      if (tile != INVALID_TILE)
      {
         tiles.insert(tile);
      }
   }

   return {tiles.begin(), tiles.end()};
}

void
Level::GenerateTextureForCollision()
{
   const auto width = static_cast< size_t >(pathFinder_.GetGridWidth());
   const auto height = static_cast< size_t >(pathFinder_.GetGridHeight());
   const size_t numChannels = 4;
   const auto size = (width * height * numChannels);

   auto data = FileManager::ImageHandleType{new unsigned char[size],
                                            [](const uint8_t* ptr) { delete[] ptr; }};
   const auto& nodes = pathFinder_.GetAllNodes();

   for (size_t h = 0; h < height; ++h)
   {
      const auto offset = height - 1 - (h % height);
      for (size_t w = 0; w < width; ++w)
      {
         const auto occupied = nodes.at(w + (width * h)).occupied_;
         const auto index =
            (w + (width * offset)) * numChannels; // Calculate the index for the start of this pixel

         auto* pixel = data.get() + index;
         pixel[0] = 255;             // R
         pixel[1] = !occupied * 255; // G
         pixel[2] = !occupied * 255; // B
         pixel[3] = 255;             // A
      }
   }

   collisionTextureData_ = {
      .m_bytes = std::move(data),
      .m_size = {width, height},
      .m_format = numChannels,
   };

   // To avoid blurry edges
   renderer::TextureProperties props;
   props.magFilter = VK_FILTER_NEAREST;
   props.minFilter = VK_FILTER_NEAREST;

   const auto* texture = renderer::TextureLibrary::CreateTexture(
      renderer::TextureType::DIFFUSE_MAP, "Collision", collisionTextureData_, props);

   collisionTexture_ = texture->GetID();
}

void
Level::LoadPremade(const std::string& fileName, const glm::ivec2& size)
{
   locked_ = false;
   levelSize_ = size;

   background_.SetLightingMaterial({
      .emissionColor = glm::vec3(1.0f),
      .emissionStrength = 0.0f,
      .opacity = 0.0f,
      .receivesLight = true,
   });
   background_.SetSpriteTextured(glm::vec2(static_cast< float >(levelSize_.x) / 2.0f,
                                           static_cast< float >(levelSize_.y) / 2.0f),
                                 size, fileName, 10);

   baseTexture_ = background_.GetTexture()->GetID();
}

void
Level::DeleteObject(Object::ID deletedObject)
{
   switch (Object::GetTypeFromID(deletedObject))
   {
      case ObjectType::PLAYER: {
      }
      break;
      case ObjectType::ENEMY: {
         auto const enemyIter = stl::find_if(enemies_, [deletedObject](const auto& enemy) {
            return enemy.GetID() == deletedObject;
         });

         utils::Assert(
            enemyIter != enemies_.end(),
            fmt::format("Level: Trying to delete an Enemy that doesn't exist! Object ID: {}",
                        deletedObject));

         enemyIter->GetSprite().ClearData();
         enemyIter->ReleaseEmitterRenderResources();
         enemyIter->ReleaseEmitterAudioResources();
         // Don't call erase
         std::iter_swap(enemyIter, enemies_.end() - 1);
         enemies_.pop_back();
      }
      break;
      case ObjectType::OBJECT: {
         const auto idxIt = objectToIdx_.find(deletedObject);

         utils::Assert(
            idxIt != objectToIdx_.end(),
            fmt::format("Level: Trying to delete an object that doesn't exist! Object type: {}",
                        Object::GetTypeString(deletedObject)));

         const size_t deletedIdx = idxIt->second;
         auto& deletedObj = objects_.at(deletedIdx);
         deletedObj.GetSprite().ClearData();
         deletedObj.ReleaseEmitterRenderResources();
         deletedObj.ReleaseEmitterAudioResources();

         objectToIdx_.erase(idxIt);
         if (deletedIdx + 1U < objects_.size())
         {
            objectToIdx_.at(objects_.back().GetID()) = deletedIdx;

            // Don't call erase
            std::swap(deletedObj, objects_.back());
         }

         objects_.pop_back();
      }
      break;
      case ObjectType::EMITTER: {
         const auto idxIt = emitterToIdx_.find(deletedObject);

         utils::Assert(
            idxIt != emitterToIdx_.end(),
            fmt::format("Level: Trying to delete an Emitter that doesn't exist! Object ID: {}",
                        deletedObject));

         const size_t deletedIdx = idxIt->second;
         auto& deletedEmitter = emitters_.at(deletedIdx);
         deletedEmitter.ReleaseRenderResources();
         deletedEmitter.ReleaseAudioResources();

         emitterToIdx_.erase(idxIt);
         if (deletedIdx + 1U < emitters_.size())
         {
            emitterToIdx_.at(emitters_.back().GetID()) = deletedIdx;
            std::swap(deletedEmitter, emitters_.back());
         }

         emitters_.pop_back();
      }
      break;
      default: {
      }
   }
}

Object&
Level::GetObjectRef(Object::ID objectID)
{
   Object* requestedObject = nullptr;

   switch (Object::GetTypeFromID(objectID))
   {
      case ObjectType::OBJECT: {
         const auto idx = objectToIdx_.at(objectID);

         requestedObject = &objects_.at(idx);
      }
      break;
      case ObjectType::ENEMY: {
         auto const enemyIt = stl::find_if(
            enemies_, [objectID](const auto& enemy) { return enemy.GetID() == objectID; });

         utils::Assert(enemyIt != enemies_.end(),
                       fmt::format("Object with Type={} and ID={} not found!",
                                   Object::GetTypeString(objectID), objectID));

         requestedObject = &(*enemyIt);
      }
      break;

      case ObjectType::PLAYER: {
         requestedObject = &player_;
      }
      break;

      case ObjectType::EMITTER: {
         const auto idx = emitterToIdx_.at(objectID);
         requestedObject = &emitters_.at(idx);
      }
      break;

      case ObjectType::ANIMATION_POINT: {
         for (auto& enemy : enemies_)
         {
            auto& points = enemy.GetAnimationKeypoints();
            auto const it = stl::find_if(
               points, [objectID](const auto& point) { return point.GetID() == objectID; });

            if (it != points.end())
            {
               requestedObject = &(*it);
               break;
            }
         }

         if (requestedObject == nullptr)
         {
            for (auto& obj : objects_)
            {
               auto& points = obj.GetAnimationKeypoints();
               auto const it = stl::find_if(
                  points, [objectID](const auto& point) { return point.GetID() == objectID; });

               if (it != points.end())
               {
                  requestedObject = &(*it);
                  break;
               }
            }
         }
      }
      break;

      case ObjectType::PATHFINDER_NODE: {
         auto& nodes = pathFinder_.GetAllNodes();
         auto const it =
            stl::find_if(nodes, [objectID](const auto& node) { return node.GetID() == objectID; });

         if (it != nodes.end())
         {
            requestedObject = &(*it);
         }
      }
      break;

      default: {
         Logger::Fatal("Level: Trying to get Object on unknown type!");
      }
   }

   // This should never happen
   // NOLINTNEXTLINE
   assert(requestedObject);

   // requestedObject will never be nullptr
   // NOLINTNEXTLINE
   return *requestedObject;
}

GameObject&
Level::GetGameObjectRef(Object::ID gameObjectID)
{
   // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast)
   return const_cast< GameObject& >(std::as_const(*this).GetGameObjectRef(gameObjectID));
}

const GameObject&
Level::GetGameObjectRef(Object::ID gameObjectID) const
{
   const auto type = Object::GetTypeFromID(gameObjectID);

   const GameObject* requestedObject = nullptr;

   switch (type)
   {
      case ObjectType::OBJECT: {
         const auto idx = objectToIdx_.at(gameObjectID);

         requestedObject = &objects_.at(idx);
      }
      break;
      case ObjectType::ENEMY: {
         auto const enemyIt = stl::find_if(
            enemies_, [gameObjectID](const auto& enemy) { return enemy.GetID() == gameObjectID; });

         utils::Assert(enemyIt != enemies_.end(),
                       fmt::format("Object with Type={} and ID={} not found!",
                                   Object::GetTypeString(gameObjectID), gameObjectID));

         requestedObject = &(*enemyIt);
      }
      break;

      case ObjectType::PLAYER: {
         requestedObject = &player_;
      }
      break;

      default: {
         Logger::Fatal("Level::GetGameObjectRef called with invalid type {}!\n",
                       Object::GetTypeString(gameObjectID));
      }
   }

   // This should never happen
   // NOLINTNEXTLINE
   assert(requestedObject);

   // requestedObject will never be nullptr
   // NOLINTNEXTLINE
   return *requestedObject;
}

void
Level::Update(bool isReverse)
{
   LOOPER_PROFILE_SCOPE_CAT("Level::Update", ProfileCategory::Simulation);
   if (!isReverse)
   {
      combatSystem_.ClearFrameEvents();
   }

   background_.Update(isReverse);

   {
      LOOPER_PROFILE_SCOPE_CAT("Player Update", ProfileCategory::Simulation);
      player_.Update(isReverse);
   }

   {
      LOOPER_PROFILE_SCOPE_CAT("Animated Objects", ProfileCategory::Simulation);
      for (auto& obj : objects_)
      {
         if (obj.Visible()
             && (obj.HasSpriteAnimation() || obj.HasAnimation() || obj.HasDynamicLight()))
         {
            obj.Update(isReverse);
         }
      }
   }

   {
      LOOPER_PROFILE_SCOPE_CAT("Enemies Update", ProfileCategory::Simulation);
      for (auto& enemy : enemies_)
      {
         if (enemy.Visible())
         {
            enemy.Update(isReverse);
         }
      }
   }

   {
      LOOPER_PROFILE_SCOPE_CAT("Emitters Update", ProfileCategory::Simulation);
      const auto dt =
         contextPointer_ != nullptr ? contextPointer_->GetDeltaTime() : time::milliseconds(0);
      const float dtSeconds = dt.count() * 0.001f;
      for (auto& emitter : emitters_)
      {
         emitter.Update(dtSeconds, isReverse);
      }
   }

   {
      LOOPER_PROFILE_SCOPE_CAT("Combat System Update", ProfileCategory::Simulation);
      const auto dt =
         contextPointer_ != nullptr ? contextPointer_->GetDeltaTime() : time::milliseconds(0);
      combatSystem_.Update(*this, dt, isReverse);
   }
}

void
Level::UpdateSpriteAnimations(time::milliseconds deltaTime)
{
   LOOPER_PROFILE_SCOPE_CAT("Sprite Animations", ProfileCategory::Simulation);
   player_.UpdateSpriteAnimationPreview(deltaTime);

   for (auto& enemy : enemies_)
   {
      if (enemy.Visible())
      {
         enemy.UpdateSpriteAnimationPreview(deltaTime);
      }
   }

   for (auto& obj : objects_)
   {
      if (obj.Visible() && obj.HasSpriteAnimation())
      {
         obj.UpdateSpriteAnimationPreview(deltaTime);
      }
   }
}

void
Level::UpdateDynamicLights(time::milliseconds deltaTime)
{
   if (!previewDynamicLights_)
   {
      return;
   }

   LOOPER_PROFILE_SCOPE_CAT("Dynamic Lights", ProfileCategory::Simulation);
   player_.UpdateDynamicLightPreview(deltaTime);

   for (auto& enemy : enemies_)
   {
      if (enemy.Visible())
      {
         enemy.UpdateDynamicLightPreview(deltaTime);
      }
   }

   for (auto& obj : objects_)
   {
      if (obj.Visible() && obj.HasDynamicLight())
      {
         obj.UpdateDynamicLightPreview(deltaTime);
      }
   }

   const float dtSeconds = deltaTime.count() * 0.001f;
   for (auto& emitter : emitters_)
   {
      if (emitter.HasDynamicLight())
      {
         emitter.UpdateDynamicLightPreview(dtSeconds);
      }
   }
}

void
Level::ResetDynamicLights()
{
   player_.ResetDynamicLight();

   for (auto& enemy : enemies_)
   {
      enemy.ResetDynamicLight();
   }

   for (auto& obj : objects_)
   {
      obj.ResetDynamicLight();
   }

   for (auto& emitter : emitters_)
   {
      emitter.ResetDynamicLight();
   }
}

void
Level::SetPreviewDynamicLights(bool preview)
{
   previewDynamicLights_ = preview;
   if (!preview)
   {
      ResetDynamicLights();
   }
}

bool
Level::GetPreviewDynamicLights() const
{
   return previewDynamicLights_;
}

void
Level::UpdateAudio(const glm::vec2& listenerPos, float dtSeconds, bool active, bool isReverse)
{
   audio::AudioEngine::SetListenerPosition(listenerPos);
   audio::AudioEngine::Update(dtSeconds);

   player_.UpdateAttachedAudio(listenerPos, dtSeconds, active, isReverse);
   for (auto& enemy : enemies_)
   {
      enemy.UpdateAttachedAudio(listenerPos, dtSeconds, active, isReverse);
   }
   for (auto& obj : objects_)
   {
      if (obj.HasAttachedEmitters())
      {
         obj.UpdateAttachedAudio(listenerPos, dtSeconds, active, isReverse);
      }
   }
   for (auto& emitter : emitters_)
   {
      emitter.UpdateAudio(listenerPos, dtSeconds, active, isReverse);
   }
}

void
Level::StopAudio()
{
   audio::AudioEngine::StopAllOneShots();
   player_.ReleaseEmitterAudioResources();
   for (auto& enemy : enemies_)
   {
      enemy.ReleaseEmitterAudioResources();
   }
   for (auto& obj : objects_)
   {
      obj.ReleaseEmitterAudioResources();
   }
   for (auto& emitter : emitters_)
   {
      emitter.ReleaseAudioResources();
   }
}

void
Level::HandleCombatAudioEvent(const CombatEvent& event) const
{
   const auto tryAttached = [this](Object::ID id, SoundTrigger trigger) -> bool {
      if (id == Object::INVALID_ID || !HasObject(id)
          || Object::GetTypeFromID(id) == ObjectType::EMITTER)
      {
         return false;
      }
      return GetGameObjectRef(id).TriggerAttachedSounds(trigger);
   };

   const auto playDefault = [&event](std::string_view clip, float volume = 0.85f,
                                     float pitchJitter = 0.05f, float maxDistance = 1400.0f) {
      audio::AudioEngine::PlayOneShot(clip, event.position,
                                      audio::OneShotParams{
                                         .bus = audio::AudioBus::SFX,
                                         .volume = volume,
                                         .pitch = 1.0f,
                                         .pitchJitter = pitchJitter,
                                         .minDistance = 110.0f,
                                         .maxDistance = maxDistance,
                                         .rolloff = 1.15f,
                                         .spatial = true,
                                      });
   };

   switch (event.type)
   {
      case CombatEventType::SHOT_FIRED:
         if (!tryAttached(event.sourceId, SoundTrigger::OnShot))
         {
            const std::string_view clip =
               (event.weaponType == WeaponType::MASTIFF) ? "sfx/mastiff_shot.wav"
                                                         : "sfx/kestrel_shot.wav";
            playDefault(clip, 0.9f, 0.06f, 1600.0f);
         }
         break;

      case CombatEventType::DRY_FIRE:
         playDefault("sfx/dry_fire.wav", 0.7f, 0.03f, 700.0f);
         break;

      case CombatEventType::RELOAD_STARTED:
         if (!tryAttached(event.sourceId, SoundTrigger::OnReload))
         {
            playDefault("sfx/reload.wav", 0.75f, 0.03f, 800.0f);
         }
         break;

      case CombatEventType::RELOAD_FINISHED:
         playDefault("sfx/weapon_switch.wav", 0.55f, 0.02f, 700.0f);
         break;

      case CombatEventType::WEAPON_SWITCHED:
         playDefault("sfx/weapon_switch.wav", 0.65f, 0.03f, 700.0f);
         break;

      case CombatEventType::HIT_ACTOR:
         if (!tryAttached(event.targetId, SoundTrigger::OnHit))
         {
            playDefault("sfx/impact_flesh.wav", 0.8f, 0.08f, 1100.0f);
         }
         break;

      case CombatEventType::HIT_WALL:
         playDefault("sfx/impact_wall.wav", 0.65f, 0.1f, 1100.0f);
         break;

      case CombatEventType::ACTOR_DIED:
         if (!tryAttached(event.targetId, SoundTrigger::OnDeath))
         {
            playDefault("sfx/actor_down.wav", 0.85f, 0.06f, 1200.0f);
         }
         break;

      case CombatEventType::WEAPON_PICKED_UP:
         playDefault("sfx/pickup.wav", 0.8f, 0.02f, 800.0f);
         break;

      case CombatEventType::WEAPON_DROPPED:
         playDefault("sfx/weapon_drop.wav", 0.6f, 0.05f, 900.0f);
         break;
   }
}

void
Level::Render()
{
   background_.Render();
   RenderGameObjects();
}

void
Level::RenderGameObjects()
{
   LOOPER_PROFILE_SCOPE_CAT("Render GameObjects", ProfileCategory::Render);
   for (auto& obj : objects_)
   {
      if (obj.Visible())
      {
         obj.Render();
      }
      else if (obj.HasAttachedEmitters())
      {
         obj.ReleaseEmitterRenderResources();
      }
   }

   for (auto& enemy : enemies_)
   {
      if (enemy.Visible())
      {
         enemy.Render();
      }
      else if (enemy.HasAttachedEmitters())
      {
         enemy.ReleaseEmitterRenderResources();
      }
   }

   player_.Render();

   for (auto& emitter : emitters_)
   {
      emitter.Render();
   }

   combatSystem_.Render();
}

void
Level::MoveObjs(const glm::vec2& moveBy)
{
   for (auto& obj : objects_)
   {
      obj.Move(moveBy);
   }

   for (auto& enemy : enemies_)
   {
      enemy.Move(moveBy);
   }

   for (auto& emitter : emitters_)
   {
      emitter.Move(moveBy);
   }

   player_.Move(moveBy);
}

const std::vector< GameObject >&
Level::GetObjects() const
{
   return objects_;
}

std::vector< GameObject >&
Level::GetObjects()
{
   return objects_;
}

const std::vector< Enemy >&
Level::GetEnemies() const
{
   return enemies_;
}

std::vector< Enemy >&
Level::GetEnemies()
{
   return enemies_;
}

Emitter&
Level::GetEmitterRef(Object::ID emitterID)
{
   // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast)
   return const_cast< Emitter& >(std::as_const(*this).GetEmitterRef(emitterID));
}

const Emitter&
Level::GetEmitterRef(Object::ID emitterID) const
{
   const auto idxIt = emitterToIdx_.find(emitterID);
   utils::Assert(idxIt != emitterToIdx_.end(),
                 fmt::format("Emitter with ID={} not found!", emitterID));
   return emitters_.at(idxIt->second);
}

const std::vector< Emitter >&
Level::GetEmitters() const
{
   return emitters_;
}

std::vector< Emitter >&
Level::GetEmitters()
{
   return emitters_;
}

glm::vec2
Level::GetEntityPosition(Object::ID id) const
{
   if (Object::GetTypeFromID(id) == ObjectType::EMITTER)
   {
      return GetEmitterRef(id).GetPosition();
   }
   return GetGameObjectRef(id).GetCenteredPosition();
}

float
Level::GetEntityRotation(Object::ID id) const
{
   if (Object::GetTypeFromID(id) == ObjectType::EMITTER)
   {
      return GetEmitterRef(id).GetRotation();
   }
   return GetGameObjectRef(id).GetSprite().GetRotation();
}

glm::vec2
Level::GetEntitySize(Object::ID id) const
{
   if (Object::GetTypeFromID(id) == ObjectType::EMITTER)
   {
      return GetEmitterRef(id).GetSize();
   }
   return GetGameObjectRef(id).GetSprite().GetSize();
}

const std::string&
Level::GetEntityName(Object::ID id) const
{
   if (Object::GetTypeFromID(id) == ObjectType::EMITTER)
   {
      return GetEmitterRef(id).GetName();
   }
   return GetGameObjectRef(id).GetName();
}

const std::string&
Level::GetEntityEditorGroup(Object::ID id) const
{
   if (Object::GetTypeFromID(id) == ObjectType::EMITTER)
   {
      return GetEmitterRef(id).editorGroup_;
   }
   return GetGameObjectRef(id).editorGroup_;
}

void
Level::SetEntityEditorGroup(Object::ID id, const std::string& group)
{
   if (Object::GetTypeFromID(id) == ObjectType::EMITTER)
   {
      GetEmitterRef(id).editorGroup_ = group;
      return;
   }
   GetGameObjectRef(id).editorGroup_ = group;
}

void
Level::MoveEntity(Object::ID id, const glm::vec2& delta)
{
   if (Object::GetTypeFromID(id) == ObjectType::EMITTER)
   {
      GetEmitterRef(id).Move(delta);
      return;
   }
   auto& gameObject = GetGameObjectRef(id);
   gameObject.Move(delta);
   gameObject.GetSprite().SetInitialPosition(gameObject.GetSprite().GetPosition());
}

void
Level::RotateEntity(Object::ID id, float angle, bool cumulative)
{
   if (Object::GetTypeFromID(id) == ObjectType::EMITTER)
   {
      GetEmitterRef(id).Rotate(angle, cumulative);
      return;
   }
   GetGameObjectRef(id).Rotate(angle, cumulative);
}

void
Level::ScaleEntity(Object::ID id, const glm::vec2& value, bool cumulative)
{
   if (Object::GetTypeFromID(id) == ObjectType::EMITTER)
   {
      GetEmitterRef(id).Scale(value, cumulative);
      return;
   }
   GetGameObjectRef(id).Scale(value, cumulative);
}

void
Level::SetPlayersPosition([[maybe_unused]] const glm::vec2& position)
{
   // m_playerPos = position;
   // m_playerPos /= m_tileSize;
}

Object::ID
Level::GetGameObjectOnLocation(const glm::vec2& screenPosition)
{
   return GetGameObjectOnLocationAndLayer(screenPosition, -1);
}

Object::ID
Level::GetGameObjectOnLocationAndLayer(const glm::vec2& screenPosition, int32_t renderLayer)
{
   const auto hits = GetGameObjectsOnLocationAndLayer(screenPosition, renderLayer);
   return hits.empty() ? Object::INVALID_ID : hits.front();
}

std::vector< Object::ID >
Level::GetGameObjectsOnLocationAndLayer(const glm::vec2& screenPosition, int32_t renderLayer,
                                        bool includeEmitters)
{
   std::vector< PickCandidate > opaqueHits;
   std::vector< PickCandidate > fallbackHits;
   const auto globalPos = contextPointer_->ScreenToGlobal(screenPosition);

   if (includeEmitters && (renderLayer == -1 || renderLayer == 0))
   {
      for (size_t i = 0; i < emitters_.size(); ++i)
      {
         const auto& emitter = emitters_.at(i);
         if (emitter.ContainsPoint(globalPos))
         {
            opaqueHits.push_back(PickCandidate{
               .id = emitter.GetID(),
               .layer = 0,
               .layerIdx = static_cast< int32_t >(i),
            });
         }
      }
   }

   if (IsInLevelBoundaries(globalPos) && pathFinder_.IsInitialized())
   {
      const auto& node = pathFinder_.GetNodeFromPosition(globalPos);
      for (const auto objectID : node.objectsOnThisNode_)
      {
         const auto& object = GetGameObjectRef(objectID);
         const auto renderInfo = object.GetSprite().GetRenderInfo();
         if (renderLayer != -1 && renderInfo.layer != renderLayer)
         {
            continue;
         }

         const PickCandidate candidate{
            .id = objectID,
            .layer = renderInfo.layer,
            .layerIdx = renderInfo.layerIdx,
         };

         const auto shape = object.GetSprite().GetCollisionShape();
         if (shape.IsPointOpaque(globalPos))
         {
            opaqueHits.push_back(candidate);
         }
         else if (shape.ContainsPoint(globalPos)
                  || object.CheckIfCollidedScreenPosion(screenPosition))
         {
            fallbackHits.push_back(candidate);
         }
      }
   }

   return SortPickCandidates(!opaqueHits.empty() ? std::move(opaqueHits)
                                                 : std::move(fallbackHits));
}

void
Level::RenderPathfinder(bool render)
{
   background_.SetTextureID(renderer::TextureType::MASK_MAP, render ? collisionTexture_ : -1);
}

void
Level::UpdateCollisionTexture()
{
   const auto& tilesChanged = pathFinder_.GetNodesModifiedLastFrame();
   auto* data = collisionTextureData_.m_bytes.get();
   const auto width = pathFinder_.GetGridWidth();
   const auto height = pathFinder_.GetGridHeight();

   if (!tilesChanged.empty() && data != nullptr)
   {
      for (const auto& tile : tilesChanged)
      {
         if (!pathFinder_.IsValidTile(tile))
         {
            continue;
         }
         const auto& node = pathFinder_.GetNodeFromTile(tile);
         const auto x = tile.first;
         const auto y = tile.second;
         const auto offset = height - 1 - (y % height);

         const auto index = (x + (width * offset)) * 4;

         auto* pixel = data + index;
         pixel[0] = 255;                   // R
         pixel[1] = !node.occupied_ * 255; // G
         pixel[2] = !node.occupied_ * 255; // B
         pixel[3] = 255;                   // A
      }

      renderer::TextureLibrary::GetTexture(collisionTexture_)->UpdateTexture(collisionTextureData_);
   }
}

renderer::Sprite&
Level::GetSprite()
{
   return background_;
}

void
Level::SetSize(const glm::ivec2& newSize)
{
   const auto oldSize = static_cast< glm::vec2 >(levelSize_);
   levelSize_ = newSize;
   background_.SetSize(newSize);
   // Make sure top left is always 0,0
   const auto diff = oldSize / 2.0f - static_cast< glm::vec2 >(newSize) / 2.0f;

   background_.Translate(glm::vec3(-diff, 0.0f));
}

} // namespace looper
