#pragma once

#include "game/animatable.hpp"
#include "game/emitter.hpp"
#include "game/object.hpp"
#include "game/sprite_animation.hpp"
#include "game/weapon.hpp"
#include "renderer/fog_of_war.hpp"
#include "renderer/lighting.hpp"
#include "renderer/types.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace looper {

// A primary object can still be part of a larger Ctrl-click selection.
inline void
RemoveFromSelection(Object::ID id, Object::ID& primary, std::vector< Object::ID >& selection)
{
   if (primary == id)
   {
      primary = Object::INVALID_ID;
   }
   std::erase(selection, id);
}

[[nodiscard]] inline std::span< const Object::ID >
TransformTargets(const Object::ID& primary, std::span< const Object::ID > selection, bool scale)
{
   if (primary != Object::INVALID_ID && (!scale || selection.empty()))
   {
      return {&primary, 1};
   }
   return selection;
}

// All pasted objects share the offset of the first valid object, including a zero offset.
[[nodiscard]] inline glm::vec2
PastePosition(const glm::vec2& position, const glm::vec2& cursor, std::optional< glm::vec2 >& offset)
{
   if (!offset)
   {
      offset = cursor - position;
   }
   return position + *offset;
}

struct ObjectSnapshot
{
   Object::ID id = Object::INVALID_ID;
   std::vector< EmitterSpec > attachedEmitters;
   std::vector< std::string > playerWeapons;
   std::vector< AnimationPoint > animationPoints;
   std::string name;
   std::string baseTexture;
   std::string editorGroup = "Default";
   AnimationPoint startAnimationPoint{Object::INVALID_ID};
   SpriteAnimationConfig spriteAnimation = {};
   EmitterSpec emitterSpec = MakeDefaultStandaloneLightSpec();
   ObjectType type = ObjectType::OBJECT;
   float rotation = 0.0f;
   int32_t renderLayer = 2;
   glm::vec2 position = {};
   glm::vec2 size = {};
   renderer::SpriteSheetFrame atlasFrame = {};
   renderer::LightingMaterial lighting = {};
   bool hasCollision = false;
   bool blocksFov = false;
   WeaponType enemyWeapon = WeaponType::NONE;
   Animatable::ANIMATION_TYPE animationType = Animatable::ANIMATION_TYPE::REVERSABLE;

   void
   CapturePath(const Animatable& path, const glm::vec2& currentPosition, float currentRotation,
               std::optional< float > previewInitialRotation)
   {
      // Paused and scrubbed previews still own a temporary transform.
      position = previewInitialRotation ? path.GetAnimationStartLocation() : currentPosition;
      rotation = previewInitialRotation.value_or(currentRotation);
      animationType = path.GetAnimationType();
      startAnimationPoint = path.GetStartAnimationPoint();
      animationPoints = path.GetAnimationKeypoints();
   }

   void
   RestorePath(Animatable& path, float forwardAngleOffset) const
   {
      path.SetAnimationType(animationType);
      path.SetAnimationStartLocation(position);
      path.SetAnimationStartRotation(rotation + forwardAngleOffset);
      auto start = startAnimationPoint;
      start.m_parent = id;
      path.SetStartAnimationPoint(start);
      path.GetStartAnimationPoint().SetID(start.GetID());

      auto points = animationPoints;
      for (auto& point : points)
      {
         point.m_parent = id;
      }
      path.SetAnimationKeypoints(std::move(points));
      path.UpdateAnimationData();
   }
};

[[nodiscard]] inline bool
FloatEqual(float a, float b, float eps = 1e-5f)
{
   return std::abs(a - b) <= eps;
}

[[nodiscard]] inline bool
AnimationPointsEqual(const AnimationPoint& a, const AnimationPoint& b)
{
   return a.GetID() == b.GetID() && FloatEqual(a.m_end.x, b.m_end.x)
          && FloatEqual(a.m_end.y, b.m_end.y)
          && FloatEqual(a.m_timeDuration.count(), b.m_timeDuration.count())
          && FloatEqual(a.m_pauseDuration.count(), b.m_pauseDuration.count())
          && a.m_rotationMode == b.m_rotationMode && FloatEqual(a.m_rotation, b.m_rotation)
          && FloatEqual(a.m_rotationDuration.count(), b.m_rotationDuration.count());
}

[[nodiscard]] inline bool
LightingMaterialsEqual(const renderer::LightingMaterial& a, const renderer::LightingMaterial& b)
{
   return FloatEqual(a.emissionColor.x, b.emissionColor.x)
          && FloatEqual(a.emissionColor.y, b.emissionColor.y)
          && FloatEqual(a.emissionColor.z, b.emissionColor.z)
          && FloatEqual(a.emissionStrength, b.emissionStrength) && FloatEqual(a.opacity, b.opacity)
          && a.receivesLight == b.receivesLight && a.hideSprite == b.hideSprite
          && a.emitterMode == b.emitterMode && FloatEqual(a.onDuration, b.onDuration)
          && FloatEqual(a.offDuration, b.offDuration) && FloatEqual(a.fadeDuration, b.fadeDuration)
          && FloatEqual(a.phaseOffset, b.phaseOffset) && FloatEqual(a.minIntensity, b.minIntensity)
          && FloatEqual(a.pulseSpeed, b.pulseSpeed) && FloatEqual(a.coneAngle, b.coneAngle)
          && FloatEqual(a.coneSoftness, b.coneSoftness)
          && FloatEqual(a.coneDirection, b.coneDirection) && a.rotationMode == b.rotationMode
          && FloatEqual(a.rotationSpeed, b.rotationSpeed) && FloatEqual(a.sweepAngle, b.sweepAngle)
          && FloatEqual(a.lightElevation, b.lightElevation)
          && FloatEqual(a.lightRadius, b.lightRadius)
          && a.ignoreHostOccluder == b.ignoreHostOccluder;
}

[[nodiscard]] inline bool
LightingSettingsEqual(const renderer::LightingSettings& a, const renderer::LightingSettings& b)
{
   return a.enabled == b.enabled && FloatEqual(a.ambient, b.ambient)
          && FloatEqual(a.intensity, b.intensity)
          && FloatEqual(a.offscreenMargin, b.offscreenMargin) && FloatEqual(a.bounce, b.bounce);
}

[[nodiscard]] inline bool
ObjectSnapshotsEqual(const ObjectSnapshot& a, const ObjectSnapshot& b)
{
   if (a.id != b.id || a.type != b.type || a.name != b.name
       || !FloatEqual(a.position.x, b.position.x) || !FloatEqual(a.position.y, b.position.y)
       || !FloatEqual(a.size.x, b.size.x) || !FloatEqual(a.size.y, b.size.y)
       || !FloatEqual(a.rotation, b.rotation) || a.baseTexture != b.baseTexture
       || !(a.atlasFrame == b.atlasFrame) || a.spriteAnimation.enabled != b.spriteAnimation.enabled
       || a.spriteAnimation.sheetPath != b.spriteAnimation.sheetPath
       || a.spriteAnimation.character != b.spriteAnimation.character
       || a.spriteAnimation.clip != b.spriteAnimation.clip
       || !FloatEqual(a.spriteAnimation.speed, b.spriteAnimation.speed)
       || a.spriteAnimation.playing != b.spriteAnimation.playing
       || !LightingMaterialsEqual(a.lighting, b.lighting) || a.renderLayer != b.renderLayer
       || a.hasCollision != b.hasCollision || a.blocksFov != b.blocksFov
       || a.editorGroup != b.editorGroup
       || a.enemyWeapon != b.enemyWeapon || a.playerWeapons != b.playerWeapons
       || a.animationType != b.animationType
       || !AnimationPointsEqual(a.startAnimationPoint, b.startAnimationPoint)
       || a.animationPoints.size() != b.animationPoints.size()
       || a.attachedEmitters.size() != b.attachedEmitters.size())
   {
      return false;
   }

   if (a.type == ObjectType::EMITTER && !EmitterSpecsEqual(a.emitterSpec, b.emitterSpec))
   {
      return false;
   }

   for (size_t i = 0; i < a.attachedEmitters.size(); ++i)
   {
      if (!EmitterSpecsEqual(a.attachedEmitters.at(i), b.attachedEmitters.at(i)))
      {
         return false;
      }
   }

   for (size_t i = 0; i < a.animationPoints.size(); ++i)
   {
      if (!AnimationPointsEqual(a.animationPoints.at(i), b.animationPoints.at(i)))
      {
         return false;
      }
   }

   return true;
}

[[nodiscard]] inline bool
ObjectSnapshotListsEqual(const std::vector< ObjectSnapshot >& a,
                         const std::vector< ObjectSnapshot >& b)
{
   if (a.size() != b.size())
   {
      return false;
   }
   for (size_t i = 0; i < a.size(); ++i)
   {
      if (!ObjectSnapshotsEqual(a.at(i), b.at(i)))
      {
         return false;
      }
   }
   return true;
}

// Only affected members need to be recorded. Names also preserve empty groups and menu order.
struct GroupSnapshot
{
   std::vector< std::string > names;
   std::vector< std::pair< Object::ID, std::string > > memberships;

   bool operator==(const GroupSnapshot&) const = default;

   using Members = std::unordered_map< std::string, std::vector< Object::ID > >;

   void
   ApplyTo(std::vector< std::string >& menu, Members& groups) const
   {
      menu = names;
      std::unordered_set< Object::ID > affected;
      affected.reserve(memberships.size());
      std::ranges::transform(memberships, std::inserter(affected, affected.end()),
                             [](const auto& member) { return member.first; });
      for (auto& entry : groups)
      {
         std::erase_if(entry.second, [&affected](const auto id) { return affected.contains(id); });
      }
      std::erase_if(groups, [this](const auto& entry) {
         return entry.second.empty() && std::ranges::find(names, entry.first) == names.end();
      });
      for (const auto& [id, group] : memberships)
      {
         groups[group].push_back(id);
      }
   }
};

struct EditorAction
{
   enum class Kind : std::uint8_t
   {
      EditObjects,
      CreateObjects,
      DeleteObjects,
      Groups,
      LevelLighting,
      LevelFogOfWar
   };

   Kind kind = Kind::EditObjects;
   std::string label;
   std::vector< ObjectSnapshot > beforeObjects;
   std::vector< ObjectSnapshot > afterObjects;
   GroupSnapshot beforeGroups;
   GroupSnapshot afterGroups;
   renderer::LightingSettings beforeLighting = {};
   renderer::LightingSettings afterLighting = {};
   renderer::FogOfWarSettings beforeFogOfWar = {};
   renderer::FogOfWarSettings afterFogOfWar = {};
};

class EditorHistory
{
 public:
   static constexpr size_t MAX_HISTORY = 100U;

   void
   Push(EditorAction action)
   {
      // Discard any redo tail after the current cursor
      while (actions_.size() > cursor_)
      {
         actions_.pop_back();
      }

      actions_.push_back(std::move(action));
      if (actions_.size() > MAX_HISTORY)
      {
         actions_.pop_front();
      }
      cursor_ = actions_.size();
   }

   [[nodiscard]] bool
   CanUndo() const
   {
      return cursor_ > 0U;
   }

   [[nodiscard]] bool
   CanRedo() const
   {
      return cursor_ < actions_.size();
   }

   [[nodiscard]] const EditorAction*
   Undo()
   {
      if (!CanUndo())
      {
         return nullptr;
      }
      --cursor_;
      return &actions_.at(cursor_);
   }

   [[nodiscard]] const EditorAction*
   Redo()
   {
      if (!CanRedo())
      {
         return nullptr;
      }
      const auto* action = &actions_.at(cursor_);
      ++cursor_;
      return action;
   }

   [[nodiscard]] std::string_view
   GetUndoLabel() const
   {
      return CanUndo() ? std::string_view(actions_.at(cursor_ - 1U).label) : std::string_view{};
   }

   [[nodiscard]] std::string_view
   GetRedoLabel() const
   {
      return CanRedo() ? std::string_view(actions_.at(cursor_).label) : std::string_view{};
   }

   void
   Clear()
   {
      actions_.clear();
      cursor_ = 0U;
   }

   [[nodiscard]] size_t
   Size() const
   {
      return actions_.size();
   }

   [[nodiscard]] size_t
   Cursor() const
   {
      return cursor_;
   }

 private:
   std::deque< EditorAction > actions_;
   size_t cursor_ = 0U;
};

} // namespace looper
