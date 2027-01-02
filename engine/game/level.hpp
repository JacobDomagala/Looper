#pragma once

#include "collision.hpp"
#include "combat.hpp"
#include "emitter.hpp"
#include "enemy.hpp"
#include "path_finder.hpp"
#include "player.hpp"
#include "renderer/fog_of_war.hpp"

#include <glm/glm.hpp>
#include <optional>
#include <unordered_map>

namespace looper {

class Application;
class GameObject;
class Game;

struct FallenBodyPlacement
{
   glm::vec2 position = {};
   float angle = 0.0f;
};

[[nodiscard]] bool
DoesBoxOverlapOccupiedCells(const PathFinder& pathFinder, const glm::ivec2& levelSize,
                            uint32_t tileSize, const glm::vec2& center, const glm::vec2& size,
                            float angle);

[[nodiscard]] std::optional< FallenBodyPlacement >
FindFreeFallenBodyPlacementOnGrid(const PathFinder& pathFinder, const glm::ivec2& levelSize,
                                  uint32_t tileSize, const glm::vec2& origin,
                                  const glm::vec2& bodyBoxSize, float preferredAngle,
                                  float maxSearchRadius = 256.0f);

class Level
{
 public:
   Object::ID
   AddGameObject(ObjectType objectType, const glm::vec2& position);

   Object::ID
   AddGameObjectWithID(ObjectType objectType, const glm::vec2& position, Object::ID forcedID);

   Object::ID
   AddEmitter(const glm::vec2& position,
              const EmitterSpec& spec = MakeDefaultStandaloneLightSpec());

   Object::ID
   AddEmitterWithID(const glm::vec2& position, Object::ID forcedID,
                    const EmitterSpec& spec = MakeDefaultStandaloneLightSpec());

   [[nodiscard]] bool
   HasObject(Object::ID id) const;

   [[nodiscard]] std::vector< Tile >
   GetTilesFromBoundingBox(const std::array< glm::vec2, 4 >& box) const;

   [[nodiscard]] std::vector< Tile >
   GetTilesFromRectangle(const std::array< glm::vec2, 4 >& rect) const;

   [[nodiscard]] Tile
   GetTileFromPosition(const glm::vec2& local) const;

   void
   MoveObjs(const glm::vec2& moveBy);

   /**
    * \brief Called whenever an ombject with collision is moved. Generates the vector of
    * occupied tiles/nodes, based on \c box
    *
    * \param[in] box Object's bounding box, needed to calculate collision
    * \param[in] currentTiles Tiles occupied by the object, up to this point
    * \param[in] objectID ID of the object that was moved
    * \param[in] hasCollision Whether moved object has collision
    *
    * \return Vector of tiles/nodes occupied by given object
    */
   std::vector< Tile >
   GameObjectMoved(const std::array< glm::vec2, 4 >& box, const std::vector< Tile >& currentTiles,
                   Object::ID objectID, bool hasCollision);

   [[nodiscard]] RasterizedTileSet
   UpdateObjectCollision(const SpriteCollisionShape& shape,
                         const std::vector< Tile >& currentBoundingTiles,
                         const std::vector< Tile >& currentSolidTiles, Object::ID objectID,
                         bool hasCollision);

   void
   FreeObjectTiles(Object::ID objectID, const std::vector< Tile >& boundingTiles,
                   const std::vector< Tile >& solidTiles);

   void
   FreeNodes(Object::ID object, const std::vector< Tile >& nodes, bool hasCollision);

   void
   OccupyNodes(Object::ID object, const std::vector< Tile >& nodes, bool hasCollision);

   void
   Create(Application* context, const std::string& name, const glm::ivec2& size);

   // pathToLevel - global path to level file (.dgl)
   void
   Load(Application* context, const std::string& pathToLevel);

   // pathToLevel - global path to level file (.dgl)
   void
   Save(const std::string& pathToLevel);

   void
   Quit();

   void
   LoadPremade(const std::string& fileName, const glm::ivec2& size);

   void
   DeleteObject(Object::ID deletedObject);

   Object&
   GetObjectRef(Object::ID objectID);

   GameObject&
   GetGameObjectRef(Object::ID gameObjectID);

   [[nodiscard]] const GameObject&
   GetGameObjectRef(Object::ID gameObjectID) const;

   [[nodiscard]] const std::vector< GameObject >&
   GetObjects() const;

   [[nodiscard]] std::vector< GameObject >&
   GetObjects();

   [[nodiscard]] const std::vector< Enemy >&
   GetEnemies() const;

   [[nodiscard]] std::vector< Enemy >&
   GetEnemies();

   [[nodiscard]] Emitter&
   GetEmitterRef(Object::ID emitterID);

   [[nodiscard]] const Emitter&
   GetEmitterRef(Object::ID emitterID) const;

   [[nodiscard]] const std::vector< Emitter >&
   GetEmitters() const;

   [[nodiscard]] std::vector< Emitter >&
   GetEmitters();

   [[nodiscard]] glm::vec2
   GetEntityPosition(Object::ID id) const;

   [[nodiscard]] float
   GetEntityRotation(Object::ID id) const;

   [[nodiscard]] glm::vec2
   GetEntitySize(Object::ID id) const;

   [[nodiscard]] const std::string&
   GetEntityName(Object::ID id) const;

   [[nodiscard]] const std::string&
   GetEntityEditorGroup(Object::ID id) const;

   void
   SetEntityEditorGroup(Object::ID id, const std::string& group);

   void
   MoveEntity(Object::ID id, const glm::vec2& delta);

   void
   RotateEntity(Object::ID id, float angle, bool cumulative = false);

   void
   ScaleEntity(Object::ID id, const glm::vec2& value, bool cumulative = false);

   void
   Update(bool isReverse);

   void
   UpdateSpriteAnimations(time::milliseconds deltaTime);

   void
   UpdateDynamicLights(time::milliseconds deltaTime);

   void
   ResetDynamicLights();

   void
   SetPreviewDynamicLights(bool preview);

   [[nodiscard]] bool
   GetPreviewDynamicLights() const;

   void
   UpdateAudio(const glm::vec2& listenerPos, float dtSeconds, bool active, bool isReverse);

   void
   StopAudio();

   void
   HandleCombatAudioEvent(const CombatEvent& event) const;

   void
   Render();

   /**
    * \brief Renders game objects
    */
   void
   RenderGameObjects();

   /**
    * \brief Checks whether \c position is inside level boundaries
    *
    * \param[in] position Position to check
    *
    * \return True if it's on the map, false otherwise
    */
   [[nodiscard]] bool
   IsInLevelBoundaries(const glm::vec2& position) const;

   [[nodiscard]] bool
   IsPointBlocked(const glm::vec2& position) const;

   [[nodiscard]] bool
   IsCircleBlocked(const glm::vec2& center, float radius) const;

   [[nodiscard]] bool
   IsShapeBlocked(const SpriteCollisionShape& shape,
                  Object::ID ignoreObjectID = Object::INVALID_ID) const;

   [[nodiscard]] std::optional< glm::vec2 >
   FindNearestFreePosition(const SpriteCollisionShape& shape,
                           Object::ID ignoreObjectID = Object::INVALID_ID,
                           float maxDistance = 32.0f) const;

   [[nodiscard]] bool
   DoesBoxOverlapOccupiedCell(const glm::vec2& center, const glm::vec2& size, float angle) const;

   [[nodiscard]] std::optional< FallenBodyPlacement >
   FindFreeFallenBodyPlacement(const glm::vec2& origin, const glm::vec2& bodyBoxSize,
                               float preferredAngle, float maxSearchRadius = 256.0f) const;

   /**
    * \brief Get collided position along the line (from-to) with smooth wall sliding.
    *
    * \return Return the collided position or \c toPos if nothing was on the path
    */
   glm::vec2
   GetCollidedPosition(const glm::vec2& fromPos, const glm::vec2& toPos,
                       float collisionRadius = 0.0f);

   glm::vec2
   GetCollidedPosition(const SpriteCollisionShape& movingShape, const glm::vec2& toPos,
                       Object::ID ignoreObjectID = Object::INVALID_ID);

   /**
    * \brief Checks collision along the line (fromPos - toPos)
    *
    * \param[in] fromPos Starting position
    * \param[in] toPos Ending position
    *
    * \return True if not collided, False otherwise
    */
   [[nodiscard]] bool
   CheckCollisionAlongTheLine(const glm::vec2& fromPos, const glm::vec2& toPos) const;

   [[nodiscard]] bool
   RaycastSolid(const glm::vec2& fromPos, const glm::vec2& toPos, glm::vec2& hitPosition,
                float& hitT) const;

   /**
    * \brief Get tiles along the line (fromPos - toPos)
    *
    * \param[in] fromPos Starting position
    * \param[in] toPos Ending position
    *
    * \return Vector of tiles
    */
   [[nodiscard]] std::vector< Tile >
   GetTilesAlongTheLine(const glm::vec2& fromPos, const glm::vec2& toPos) const;

   void
   GenerateTextureForCollision();

   void
   LockCamera();

   void
   UnlockCamera();

   [[nodiscard]] bool
   IsCameraLocked() const;

   glm::vec2
   GetLevelPosition() const;

   [[nodiscard]] glm::ivec2
   GetSize() const;

   void
   SetSize(const glm::ivec2& newSize);

   PathFinder&
   GetPathfinder();

   [[nodiscard]] const Player&
   GetPlayer() const;

   [[nodiscard]] Player&
   GetPlayer();

   void
   RenderPathfinder(bool render);

   void
   UpdateCollisionTexture();

   renderer::Sprite&
   GetSprite();

   void
   SetPlayersPosition(const glm::vec2& position);

   Object::ID
   GetGameObjectOnLocation(const glm::vec2& screenPosition);

   Object::ID
   GetGameObjectOnLocationAndLayer(const glm::vec2& screenPosition, int32_t renderLayer);

   [[nodiscard]] std::vector< Object::ID >
   GetGameObjectsOnLocationAndLayer(const glm::vec2& screenPosition, int32_t renderLayer,
                                    bool includeEmitters = false);

   [[nodiscard]] uint32_t
   GetTileSize() const;

   [[nodiscard]] size_t
   GetNumOfObjects() const;

   [[nodiscard]] const renderer::LightingSettings&
   GetLightingSettings() const;

   void
   SetLightingSettings(const renderer::LightingSettings& settings);

   [[nodiscard]] const renderer::FogOfWarSettings&
   GetFogOfWarSettings() const;

   void
   SetFogOfWarSettings(const renderer::FogOfWarSettings& settings);

   [[nodiscard]] bool
   IsPointInPlayerFOV(const glm::vec2& worldPoint) const;

   void
   UpdateFogOfWarVisibility(float dtSeconds, bool active);

   [[nodiscard]] CombatSystem&
   GetCombatSystem();

   [[nodiscard]] const CombatSystem&
   GetCombatSystem() const;

 private:
   renderer::LightingSettings lighting_;
   renderer::FogOfWarSettings fogOfWar_;
   bool previewDynamicLights_ = true;
   Application* contextPointer_ = nullptr;
   renderer::Sprite background_ = {};
   PathFinder pathFinder_ = {};

   // Base texture and collision texture
   renderer::TextureID baseTexture_ = {};
   renderer::TextureID collisionTexture_ = {};
   FileManager::ImageData collisionTextureData_ = {};

   bool locked_ = false;

   std::string name_ = "DummyName";
   glm::ivec2 levelSize_ = {0, 0};
   uint32_t tileWidth_ = 32;

   Player player_ = {};
   std::vector< Enemy > enemies_ = {};
   std::unordered_map< Object::ID, size_t > objectToIdx_ = {};
   std::vector< GameObject > objects_ = {};
   std::unordered_map< Object::ID, size_t > emitterToIdx_;
   std::vector< Emitter > emitters_;
   CombatSystem combatSystem_ = {};
};

} // namespace looper