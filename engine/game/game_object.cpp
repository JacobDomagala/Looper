#include "game_object.hpp"
#include "application.hpp"
#include "game.hpp"
#include "renderer/camera/collision_camera.hpp"
#include "renderer/texture.hpp"
#include "renderer/window/window.hpp"
#include "utils/file_manager.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iterator>
#include <numbers>

namespace looper {

GameObject::GameObject(Application* application, const glm::vec2& position, const glm::vec2& size,
                       const std::string& sprite, ObjectType type)
   : Object(type), appHandle_(application)
{
   uint32_t renderLayer = 2;
   switch (type)
   {
      case ObjectType::ENEMY:
      case ObjectType::PLAYER: {
         renderLayer = 1;
      }
      break;
      default: {
      }
   }

   sprite_.SetLightingMaterial({
      .emissionColor = glm::vec3(1.0f),
      .emissionStrength = 0.0f,
      .opacity = 1.0f,
      .receivesLight = true,
   });
   sprite_.SetSpriteTextured(position, size, sprite, renderLayer);
   baseTextureName_ = sprite;
   currentGameObjectState_.visible_ = true;
   currentGameObjectState_.previousPosition_ = glm::vec2(position);
   animationStartPosition_ = sprite_.GetPosition();
   startAnimationPoint_.m_parent = GetID();
   startAnimationPoint_.m_end = sprite_.GetPosition();
   SetAnimationStartRotation(sprite_.GetRotation() + GetForwardAngleOffset());
   ResetAnimation();

   UpdateCollision();
}

GameObject::~GameObject()
{
   if (appHandle_ != nullptr && appHandle_->HasLevel())
   {
      appHandle_->GetLevel().FreeObjectTiles(id_, nodes_, collisionNodes_);
   }
}

void
GameObject::Setup(Application* application, const glm::vec2& position, const glm::vec2& size,
                  const std::string& sprite, ObjectType type, uint32_t renderLayer,
                  bool syncCollision)
{
   Object::Setup(type);

   appHandle_ = application;

   switch (type)
   {
      case ObjectType::ENEMY:
      case ObjectType::PLAYER: {
         renderLayer = 1;
      }
      break;
      default: {
      }
   }

   sprite_.SetLightingMaterial({
      .emissionColor = glm::vec3(1.0f),
      .emissionStrength = 0.0f,
      .opacity = 1.0f,
      .receivesLight = true,
   });
   sprite_.SetSpriteTextured(position, size, sprite, renderLayer);
   baseTextureName_ = sprite;
   atlasFrame_ = {};
   sprite_.SetSheetFrame({});
   spriteAnimator_.Clear();
   attachedEmitters_.clear();
   currentGameObjectState_.visible_ = true;
   currentGameObjectState_.previousPosition_ = position;
   animationPoints_.clear();
   startAnimationPoint_ = AnimationPoint(GetID());
   animationStartPosition_ = sprite_.GetPosition();
   startAnimationPoint_.m_end = sprite_.GetPosition();
   SetAnimationStartRotation(sprite_.GetRotation() + GetForwardAngleOffset());
   ResetAnimation();

   if (syncCollision)
   {
      UpdateCollision();
   }
   else
   {
      updateCollision_ = true;
   }
}


bool
GameObject::CheckIfCollidedScreenPosion(const glm::vec2& screenPosition) const
{
   const renderer::CollisionCamera camera(appHandle_->GetCamera().GetPosition(), &sprite_);
   return camera.CheckCollision(appHandle_->ScreenToGlobal(screenPosition));
}

glm::vec2
GameObject::GetScreenPositionPixels() const
{
   return appHandle_->GlobalToScreen(sprite_.GetPosition());
}

bool
GameObject::Visible() const
{
   return currentGameObjectState_.visible_;
}

void
GameObject::SetSize(const glm::vec2& newSize)
{
   sprite_.SetSize(newSize);
   updateCollision_ = true;
}

void
GameObject::SetColor(const glm::vec4& color)
{
   sprite_.SetColor(color);
}

glm::ivec2
GameObject::GetSize() const
{
   return sprite_.GetSize();
}

glm::vec2
GameObject::GetPosition() const
{
   return sprite_.GetPosition();
}

glm::vec2
GameObject::GetPreviousPosition() const
{
   return currentGameObjectState_.previousPosition_;
}

glm::vec2
GameObject::GetCenteredPosition() const
{
   return sprite_.GetPosition();
   // return currentGameObjectState_.centeredPosition_;
}

const renderer::Sprite&
GameObject::GetSprite() const
{
   return sprite_;
}

renderer::Sprite&
GameObject::GetSprite()
{
   return sprite_;
}

void
GameObject::CreateSpriteTextured(const glm::vec3& position, const glm::ivec2& size,
                                 const std::string& fileName)
{
   baseTextureName_ = fileName;
   sprite_.SetSpriteTextured(position, size, fileName);
}

void
GameObject::SetBaseTexture(const std::string& fileName)
{
   baseTextureName_ = fileName;
   if (!spriteAnimator_.IsActive())
   {
      sprite_.SetTextureFromFile(fileName);
      updateCollision_ = true;
   }
}

std::string
GameObject::GetBaseTextureName() const
{
   return baseTextureName_.empty() ? sprite_.GetTextureName() : baseTextureName_;
}

void
GameObject::SetAtlasFrame(const renderer::SpriteSheetFrame& frame)
{
   atlasFrame_ = SanitizeAtlasFrame(frame);
   if (!spriteAnimator_.IsActive())
   {
      sprite_.SetSheetFrame(atlasFrame_);
      updateCollision_ = true;
   }
}

void
GameObject::ClearAtlasFrame()
{
   SetAtlasFrame({});
}

bool
GameObject::HasAtlasFrame() const
{
   return atlasFrame_.IsAtlas();
}

const renderer::SpriteSheetFrame&
GameObject::GetAtlasFrame() const
{
   return atlasFrame_;
}

void
GameObject::ApplyAnimationSetToSprite(const SpriteAnimationSet& animSet)
{
   sprite_.SetTextureFromFile(animSet.albedoTexture);

   if (!animSet.normalTexture.empty()
       && std::filesystem::exists(IMAGES_DIR / animSet.normalTexture))
   {
      const auto* normalTex = renderer::TextureLibrary::GetTexture(
         renderer::TextureType::NORMAL_MAP, animSet.normalTexture);
      if (normalTex != nullptr)
      {
         sprite_.SetTextureID(renderer::TextureType::NORMAL_MAP, normalTex->GetID());
      }
   }
   if (!animSet.heightTexture.empty()
       && std::filesystem::exists(IMAGES_DIR / animSet.heightTexture))
   {
      const auto* heightTex = renderer::TextureLibrary::GetTexture(
         renderer::TextureType::HEIGHT_MAP, animSet.heightTexture);
      if (heightTex != nullptr)
      {
         sprite_.SetTextureID(renderer::TextureType::HEIGHT_MAP, heightTex->GetID());
      }
   }

   sprite_.SetModifiers({.scale = {animSet.sizeMultiplier, animSet.sizeMultiplier}});
   sprite_.SetSheetFrame(spriteAnimator_.GetCurrentSheetFrame());
   updateCollision_ = true;
}

bool
GameObject::SetSpriteAnimation(const SpriteAnimationConfig& config)
{
   if (baseTextureName_.empty())
   {
      baseTextureName_ = sprite_.GetTextureName();
   }

   const bool active = spriteAnimator_.Configure(config);
   if (active)
   {
      ApplyAnimationSetToSprite(*spriteAnimator_.GetAnimationSet());
      return true;
   }

   if (!baseTextureName_.empty())
   {
      sprite_.SetTextureFromFile(baseTextureName_);
   }
   sprite_.SetModifiers({.scale = {1.0f, 1.0f}});
   sprite_.SetSheetFrame(atlasFrame_);
   updateCollision_ = true;
   return false;
}

bool
GameObject::SwitchSpriteAnimationSet(const std::string& sheetPath, const std::string& characterName,
                                     std::string_view preferredClip, bool restartIfSame)
{
   if (baseTextureName_.empty())
   {
      baseTextureName_ = sprite_.GetTextureName();
   }

   const auto* prevSet = spriteAnimator_.GetAnimationSet();
   if (!spriteAnimator_.SwitchAnimationSet(sheetPath, characterName, preferredClip, restartIfSame))
   {
      return false;
   }

   const auto* newSet = spriteAnimator_.GetAnimationSet();
   if (newSet != nullptr && newSet != prevSet)
   {
      ApplyAnimationSetToSprite(*newSet);
   }
   else
   {
      ApplySpriteAnimationFrame();
   }
   return true;
}

bool
GameObject::RestoreBaseSpriteAnimationSet(std::string_view preferredClip, bool restartIfSame)
{
   const auto* prevSet = spriteAnimator_.GetAnimationSet();
   if (!spriteAnimator_.RestoreBaseAnimationSet(preferredClip, restartIfSame))
   {
      return false;
   }

   const auto* newSet = spriteAnimator_.GetAnimationSet();
   if (newSet != nullptr && newSet != prevSet)
   {
      ApplyAnimationSetToSprite(*newSet);
   }
   else
   {
      ApplySpriteAnimationFrame();
   }
   return true;
}

void
GameObject::ClearSpriteAnimation()
{
   SetSpriteAnimation({});
}

bool
GameObject::HasSpriteAnimation() const
{
   return spriteAnimator_.IsActive();
}

const SpriteAnimationConfig&
GameObject::GetSpriteAnimationConfig() const
{
   return spriteAnimator_.GetConfig();
}

SpriteAnimator&
GameObject::GetSpriteAnimator()
{
   return spriteAnimator_;
}

const SpriteAnimator&
GameObject::GetSpriteAnimator() const
{
   return spriteAnimator_;
}

float
GameObject::GetForwardAngleOffset() const
{
   return spriteAnimator_.GetForwardAngleOffset();
}

float
GameObject::GetWorldFacingAngle() const
{
   return sprite_.GetRotation() + GetForwardAngleOffset();
}

size_t
GameObject::AddEmitter(const EmitterSpec& spec)
{
   attachedEmitters_.emplace_back(spec);
   return attachedEmitters_.size() - 1U;
}

void
GameObject::RemoveEmitter(size_t index)
{
   if (index >= attachedEmitters_.size())
   {
      return;
   }
   attachedEmitters_.at(index).ReleaseRenderResources();
   attachedEmitters_.at(index).ReleaseAudioResources();
   attachedEmitters_.erase(attachedEmitters_.begin() + static_cast< std::ptrdiff_t >(index));
}

void
GameObject::ClearEmitters()
{
   for (auto& emitter : attachedEmitters_)
   {
      emitter.ReleaseRenderResources();
      emitter.ReleaseAudioResources();
   }
   attachedEmitters_.clear();
}

void
GameObject::SetEmitterSpecs(const std::vector< EmitterSpec >& specs)
{
   if (attachedEmitters_.size() > specs.size())
   {
      for (size_t i = specs.size(); i < attachedEmitters_.size(); ++i)
      {
         attachedEmitters_.at(i).ReleaseRenderResources();
         attachedEmitters_.at(i).ReleaseAudioResources();
      }
      attachedEmitters_.resize(specs.size());
   }

   for (size_t i = 0; i < specs.size(); ++i)
   {
      if (i < attachedEmitters_.size())
      {
         attachedEmitters_.at(i).SetSpec(specs.at(i));
      }
      else
      {
         attachedEmitters_.emplace_back(specs.at(i));
      }
   }
}

std::vector< EmitterSpec >
GameObject::GetEmitterSpecs() const
{
   std::vector< EmitterSpec > result;
   result.reserve(attachedEmitters_.size());
   std::ranges::transform(attachedEmitters_, std::back_inserter(result),
                          [](const auto& emitter) { return emitter.GetSpec(); });
   return result;
}

const std::vector< AttachedEmitter >&
GameObject::GetAttachedEmitters() const
{
   return attachedEmitters_;
}

std::vector< AttachedEmitter >&
GameObject::GetAttachedEmitters()
{
   return attachedEmitters_;
}

bool
GameObject::HasAttachedEmitters() const
{
   return !attachedEmitters_.empty();
}

void
GameObject::ReleaseEmitterRenderResources()
{
   for (auto& emitter : attachedEmitters_)
   {
      emitter.ReleaseRenderResources();
   }
}

void
GameObject::ReleaseEmitterAudioResources()
{
   for (auto& emitter : attachedEmitters_)
   {
      emitter.ReleaseAudioResources();
   }
}

void
GameObject::UpdateAttachedAudio(const glm::vec2& listenerPos, float dtSeconds, bool active,
                                bool isReverse)
{
   if (attachedEmitters_.empty())
   {
      return;
   }
   const auto pos = GetPosition();
   const float facing = GetWorldFacingAngle();
   const bool emitterActive = active && Visible();
   for (auto& emitter : attachedEmitters_)
   {
      emitter.UpdateAudio(pos, facing, listenerPos, dtSeconds, emitterActive, isReverse);
   }
}

bool
GameObject::TriggerAttachedSounds(SoundTrigger trigger) const
{
   if (attachedEmitters_.empty())
   {
      return false;
   }
   const auto pos = GetPosition();
   const float facing = GetWorldFacingAngle();
   bool fired = false;
   for (const auto& emitter : attachedEmitters_)
   {
      const auto& spec = emitter.GetSpec();
      if (spec.enabled && spec.kind == EmitterKind::Sound && spec.sound.trigger == trigger
          && !spec.sound.clipPath.empty())
      {
         emitter.TriggerSound(pos, facing);
         fired = true;
      }
   }
   return fired;
}

void
GameObject::ApplySpriteAnimationFrame()
{
   if (spriteAnimator_.IsActive())
   {
      sprite_.SetSheetFrame(spriteAnimator_.GetCurrentSheetFrame());
   }
}

void
GameObject::UpdateSpriteAnimationPreview(time::milliseconds deltaTime)
{
   if (spriteAnimator_.IsActive())
   {
      spriteAnimator_.UpdatePreview(deltaTime);
      ApplySpriteAnimationFrame();
   }
}

bool
GameObject::HasDynamicLight() const
{
   return sprite_.HasDynamicLight()
          || std::ranges::any_of(attachedEmitters_,
                                 [](const auto& emitter) { return emitter.HasDynamicLight(); });
}

void
GameObject::UpdateDynamicLightPreview(time::milliseconds deltaTime)
{
   const float dtSeconds = deltaTime.count() * 0.001f;
   if (sprite_.HasDynamicLight())
   {
      sprite_.StepLightTime(dtSeconds);
   }
   for (auto& emitter : attachedEmitters_)
   {
      emitter.UpdatePreview(dtSeconds);
   }
}

void
GameObject::ResetDynamicLight()
{
   sprite_.ResetLightTime();
   for (auto& emitter : attachedEmitters_)
   {
      emitter.ResetDynamicLight();
   }
}

void
GameObject::SetHasCollision(bool hasCollision, bool syncCollision)
{
   if (hasCollision == hasCollision_)
   {
      return;
   }

   hasCollision_ = hasCollision;
   if (syncCollision)
   {
      UpdateCollision();
   }
   else
   {
      updateCollision_ = true;
   }
}

bool
GameObject::GetHasCollision() const
{
   return hasCollision_;
}

void
GameObject::SetBlocksFov(bool blocks)
{
   sprite_.SetBlocksFov(blocks);
}

bool
GameObject::GetBlocksFov() const
{
   return sprite_.GetBlocksFov();
}

void
GameObject::SetName(const std::string& name)
{
   name_ = name;
}

const std::string&
GameObject::GetName() const
{
   return name_;
}

void
GameObject::SyncCollision()
{
   UpdateCollision();
}

void
GameObject::UpdateCollision()
{
   if (appHandle_ == nullptr || !appHandle_->HasLevel())
   {
      return;
   }

   sprite_.UpdateBoundingBox();
   auto updated = appHandle_->GetLevel().UpdateObjectCollision(
      sprite_.GetCollisionShape(), nodes_, collisionNodes_, id_, hasCollision_);
   nodes_ = std::move(updated.boundingTiles);
   collisionNodes_ = std::move(updated.solidTiles);
   updateCollision_ = false;
}

const std::vector< Tile >&
GameObject::GetOccupiedNodes() const
{
   return nodes_;
}

const std::vector< Tile >&
GameObject::GetCollisionNodes() const
{
   return collisionNodes_;
}

void
GameObject::Move(const glm::vec2& moveBy)
{
   currentGameObjectState_.previousPosition_ = sprite_.GetPosition();
   sprite_.Translate(glm::vec3(moveBy, 0.0f));

   updateCollision_ = true;
}

void
GameObject::Scale(const glm::vec2& scaleVal, bool cumulative)
{
   cumulative ? sprite_.ScaleCumulative(scaleVal) : sprite_.Scale(scaleVal);

   updateCollision_ = true;
}

void
GameObject::Rotate(float angle, bool cumulative)
{
   cumulative ? sprite_.RotateCumulative(angle) : sprite_.Rotate(angle);
   updateCollision_ = true;
}

void
GameObject::Update(bool isReverse)
{
   if (isReverse)
   {
      currentGameObjectState_ = gameObjectStatesQueue_.GetLastState();
   }
   else
   {
      gameObjectStatesQueue_.PushState(currentGameObjectState_);
   }

   sprite_.Update(isReverse);

   if (isReverse)
   {
      UpdateInternal(true);
      for (auto& emitter : attachedEmitters_)
      {
         emitter.Update(0.0f, true);
      }
      if (GetType() == ObjectType::OBJECT && HasAnimation())
      {
         Animatable::UpdateAnimation(true);
      }
      spriteAnimator_.RestoreState();
      ApplySpriteAnimationFrame();
      updateCollision_ = true;
   }
   else
   {
      spriteAnimator_.SaveState();
      UpdateInternal(false);
      const auto dt = appHandle_ != nullptr ? appHandle_->GetDeltaTime() : time::milliseconds(0);
      const float dtSeconds = dt.count() * 0.001f;
      sprite_.StepLightTime(dtSeconds);
      for (auto& emitter : attachedEmitters_)
      {
         emitter.Update(dtSeconds, false);
      }
      if (GetType() == ObjectType::OBJECT && HasAnimation())
      {
         const auto moveBy = Animate(dt);
         if (glm::length(moveBy) > 0.0f)
         {
            Move(moveBy);
         }
         if (const auto animRot = GetAnimationRotation(); animRot.has_value())
         {
            const float viewAngle = std::remainder(*animRot - GetForwardAngleOffset(),
                                                   2.0f * std::numbers::pi_v< float >);
            Rotate(viewAngle);
         }
         if (AnimationFinished())
         {
            const auto snapDelta = GetAnimationStartLocation() - GetPosition();
            if (glm::length(snapDelta) > 0.0f)
            {
               Move(snapDelta);
            }
         }
         Animatable::UpdateAnimation(false);
      }
      spriteAnimator_.Step(dt);
      ApplySpriteAnimationFrame();
   }
}

void
GameObject::Render()
{
   if (updateCollision_)
   {
      UpdateCollision();
      updateCollision_ = false;
   }

   sprite_.Render();

   if (!attachedEmitters_.empty())
   {
      const auto pos = GetPosition();
      const float facing = GetWorldFacingAngle();
      const bool visible = Visible();
      for (auto& emitter : attachedEmitters_)
      {
         emitter.Render(pos, facing, visible);
      }
   }
}

Game*
GameObject::ConvertToGameHandle()
{
   auto* gameHandle = dynamic_cast< Game* >(appHandle_);
   if (gameHandle == nullptr)
   {
      Logger::Fatal("GameObject: Game logic called not from Game class");
   }

   return gameHandle;
}

} // namespace looper
