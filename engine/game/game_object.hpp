#pragma once

#include "animatable.hpp"
#include "common.hpp"
#include "emitter.hpp"
#include "object.hpp"
#include "sprite_animation.hpp"
#include "state_list.hpp"
// #include "Shader.hpp"
#include "renderer/sprite.hpp"

#include <glm/glm.hpp>

namespace looper {

class Application;
class Game;

class GameObject : public Object, public Animatable
{
 public:
   GameObject(Application* application, const glm::vec2& position, const glm::vec2& size,
              const std::string& sprite, ObjectType type);
   GameObject() = default;
   ~GameObject() override;

   void
   Setup(Application* application, const glm::vec2& position, const glm::vec2& size,
         const std::string& sprite, ObjectType type, uint32_t renderLayer,
         bool syncCollision = true);

   virtual void
   Hit(int32_t /*dmg*/)
   {
   }

   [[nodiscard]] virtual bool
   Visible() const;

   // SETERS
   virtual void
   SetColor(const glm::vec4& color);

   virtual void
   SetName(const std::string& name);

   virtual void
   SetSize(const glm::vec2& newSize);

   // GETERS

   // Get size of object
   [[nodiscard]] virtual glm::ivec2
   GetSize() const;

   // Get centered position in global(Vulkan) coords
   [[nodiscard]] virtual glm::vec2
   GetCenteredPosition() const;

   // Get position in global (Vulkan) coords
   [[nodiscard]] virtual glm::vec2
   GetPosition() const;

   [[nodiscard]] glm::vec2
   GetPreviousPosition() const;

   [[nodiscard]] virtual bool
   CheckIfCollidedScreenPosion(const glm::vec2& screenPosition) const;

   // Get position in (0,0) to (WIDTH, HEIGHT) screen coords (0,0 BEING TOP LEFT CORNER)
   [[nodiscard]] virtual glm::vec2
   GetScreenPositionPixels() const;

   [[nodiscard]] virtual const renderer::Sprite&
   GetSprite() const;

   virtual renderer::Sprite&
   GetSprite();

   [[nodiscard]] const std::string&
   GetName() const;

   // Create sprite with texture from 'fileName'
   virtual void
   CreateSpriteTextured(const glm::vec3& position = glm::vec3{},
                        const glm::ivec2& size = glm::ivec2(16, 16),
                        const std::string& fileName = "Default.png");

   void
   SetBaseTexture(const std::string& fileName);

   [[nodiscard]] std::string
   GetBaseTextureName() const;

   void
   SetAtlasFrame(const renderer::SpriteSheetFrame& frame);

   void
   ClearAtlasFrame();

   [[nodiscard]] bool
   HasAtlasFrame() const;

   [[nodiscard]] const renderer::SpriteSheetFrame&
   GetAtlasFrame() const;

   bool
   SetSpriteAnimation(const SpriteAnimationConfig& config);

   bool
   SwitchSpriteAnimationSet(const std::string& sheetPath, const std::string& characterName,
                            std::string_view preferredClip = {}, bool restartIfSame = false);

   bool
   RestoreBaseSpriteAnimationSet(std::string_view preferredClip = {}, bool restartIfSame = false);

   void
   ClearSpriteAnimation();

   [[nodiscard]] bool
   HasSpriteAnimation() const;

   [[nodiscard]] const SpriteAnimationConfig&
   GetSpriteAnimationConfig() const;

   [[nodiscard]] SpriteAnimator&
   GetSpriteAnimator();

   [[nodiscard]] const SpriteAnimator&
   GetSpriteAnimator() const;

   [[nodiscard]] float
   GetForwardAngleOffset() const;

   [[nodiscard]] float
   GetWorldFacingAngle() const;

   size_t
   AddEmitter(const EmitterSpec& spec = MakeDefaultAttachedLightSpec());

   void
   RemoveEmitter(size_t index);

   void
   ClearEmitters();

   void
   SetEmitterSpecs(const std::vector< EmitterSpec >& specs);

   [[nodiscard]] std::vector< EmitterSpec >
   GetEmitterSpecs() const;

   [[nodiscard]] const std::vector< AttachedEmitter >&
   GetAttachedEmitters() const;

   [[nodiscard]] std::vector< AttachedEmitter >&
   GetAttachedEmitters();

   [[nodiscard]] bool
   HasAttachedEmitters() const;

   void
   ReleaseEmitterRenderResources();

   void
   ReleaseEmitterAudioResources();

   void
   UpdateAttachedAudio(const glm::vec2& listenerPos, float dtSeconds, bool active, bool isReverse);

   bool
   TriggerAttachedSounds(SoundTrigger trigger) const;

   void
   ApplySpriteAnimationFrame();

   void
   UpdateSpriteAnimationPreview(time::milliseconds deltaTime);

   [[nodiscard]] bool
   HasDynamicLight() const;

   void
   UpdateDynamicLightPreview(time::milliseconds deltaTime);

   void
   ResetDynamicLight();

   // Move object by 'moveBy'
   virtual void
   Move(const glm::vec2& moveBy);

   virtual void
   Scale(const glm::vec2& scaleVal, bool cumulative = false);

   virtual void
   Rotate(float angle, bool cumulative = false);

   // Render object
   virtual void
   Render();

   virtual void
   Update(bool isReverse);

   void
   SetHasCollision(bool hasCollision, bool syncCollision = true);

   // Only used by editor when unselected by user
   [[nodiscard]] bool
   GetHasCollision() const;

   void
   SetBlocksFov(bool blocks);

   [[nodiscard]] bool
   GetBlocksFov() const;

   [[nodiscard]] const std::vector< Tile >&
   GetOccupiedNodes() const;

   [[nodiscard]] const std::vector< Tile >&
   GetCollisionNodes() const;

   void
   SyncCollision();

   std::string editorGroup_ = "Default";

 protected:
   // should be overriden by derrived class
   // used by GameObject::Update
   virtual void
   UpdateInternal(bool /*isReverse*/)
   {
   }

   void
   ApplyAnimationSetToSprite(const SpriteAnimationSet& animSet);

   void
   UpdateCollision();

   Game*
   ConvertToGameHandle();

   struct State
   {
      glm::vec2 previousPosition_ = {};

      // should this object be visible
      bool visible_ = false;
   };

   StateList< State > gameObjectStatesQueue_ = {};
   State currentGameObjectState_ = {};
   std::vector< Tile > nodes_;
   std::vector< Tile > collisionNodes_;

   Application* appHandle_ = nullptr;

   bool hasCollision_ = false;
   bool updateCollision_ = false;

   // object's sprite
   renderer::Sprite sprite_ = {};
   std::string baseTextureName_;
   renderer::SpriteSheetFrame atlasFrame_;
   SpriteAnimator spriteAnimator_;
   std::vector< AttachedEmitter > attachedEmitters_;

   std::string name_ = "DummyName";
   };

} // namespace looper
