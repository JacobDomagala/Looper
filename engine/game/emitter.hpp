#pragma once

#include "audio/audio_engine.hpp"
#include "object.hpp"
#include "renderer/light_render_slot.hpp"
#include "renderer/lighting.hpp"
#include "state_list.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace looper {

// Shared emitter foundation for Light, Sound, and Regional emitters.
enum class EmitterKind : std::uint8_t
{
   Light = 0,
   Sound = 1
};

[[nodiscard]] inline std::string_view
EmitterKindToString(EmitterKind kind)
{
   switch (kind)
   {
      case EmitterKind::Sound:
         return "Sound";
      case EmitterKind::Light:
      default:
         return "Light";
   }
}

[[nodiscard]] inline EmitterKind
EmitterKindFromString(std::string_view value)
{
   if (value == "Sound" || value == "sound")
   {
      return EmitterKind::Sound;
   }
   return EmitterKind::Light;
}

enum class SoundTrigger : std::uint8_t
{
   Continuous = 0,
   OnShot,
   OnReload,
   OnHit,
   OnDeath,
   Manual
};

[[nodiscard]] inline std::string_view
SoundTriggerToString(SoundTrigger trigger)
{
   switch (trigger)
   {
      case SoundTrigger::OnShot:
         return "OnShot";
      case SoundTrigger::OnReload:
         return "OnReload";
      case SoundTrigger::OnHit:
         return "OnHit";
      case SoundTrigger::OnDeath:
         return "OnDeath";
      case SoundTrigger::Manual:
         return "Manual";
      case SoundTrigger::Continuous:
      default:
         return "Continuous";
   }
}

[[nodiscard]] inline SoundTrigger
SoundTriggerFromString(std::string_view value)
{
   if (value == "OnShot" || value == "on_shot")
   {
      return SoundTrigger::OnShot;
   }
   if (value == "OnReload" || value == "on_reload")
   {
      return SoundTrigger::OnReload;
   }
   if (value == "OnHit" || value == "on_hit")
   {
      return SoundTrigger::OnHit;
   }
   if (value == "OnDeath" || value == "on_death")
   {
      return SoundTrigger::OnDeath;
   }
   if (value == "Manual" || value == "manual")
   {
      return SoundTrigger::Manual;
   }
   return SoundTrigger::Continuous;
}

// Spatial shape shared by point/area/regional emitters (e.g. room ambient/music zones in #245).
enum class EmitterRegionShape : std::uint8_t
{
   Point = 0,
   Circle,
   Rectangle
};

[[nodiscard]] inline std::string_view
EmitterRegionShapeToString(EmitterRegionShape shape)
{
   switch (shape)
   {
      case EmitterRegionShape::Circle:
         return "Circle";
      case EmitterRegionShape::Rectangle:
         return "Rectangle";
      case EmitterRegionShape::Point:
      default:
         return "Point";
   }
}

[[nodiscard]] inline EmitterRegionShape
EmitterRegionShapeFromString(std::string_view value)
{
   if (value == "Circle" || value == "circle")
   {
      return EmitterRegionShape::Circle;
   }
   if (value == "Rectangle" || value == "rectangle")
   {
      return EmitterRegionShape::Rectangle;
   }
   return EmitterRegionShape::Point;
}

struct EmitterRegion
{
   EmitterRegionShape shape = EmitterRegionShape::Point;
   float radius = 256.0f;
   glm::vec2 halfExtents = {128.0f, 128.0f};
   float falloff = 64.0f;

   [[nodiscard]] bool
   IsRegional() const
   {
      return shape != EmitterRegionShape::Point;
   }

   [[nodiscard]] float
   SignedDistance(const glm::vec2& emitterPos, float emitterRotationRad,
                  const glm::vec2& queryPoint) const;

   [[nodiscard]] bool
   ContainsPoint(const glm::vec2& emitterPos, float emitterRotationRad,
                 const glm::vec2& queryPoint) const;

   // Returns [0, 1]: 1.0 inside the region, smoothly decaying to 0.0 over 'falloff' outside.
   [[nodiscard]] float
   EvaluateWeight(const glm::vec2& emitterPos, float emitterRotationRad,
                  const glm::vec2& queryPoint) const;
};

[[nodiscard]] EmitterRegion
SanitizeEmitterRegion(EmitterRegion region);

struct LightEmitterParams
{
   glm::vec3 color = {1.0f, 1.0f, 1.0f};
   float strength = 6.0f;

   // Time-based emitter modulation
   renderer::LightEmitterMode emitterMode = renderer::LightEmitterMode::Static;
   float onDuration = 2.0f;
   float offDuration = 1.0f;
   float fadeDuration = 0.0f;
   float phaseOffset = 0.0f;
   float minIntensity = 0.0f;
   float pulseSpeed = 1.0f;

   // Directional cone light (360 degrees = omnidirectional)
   float coneAngle = 360.0f;
   float coneSoftness = 0.25f;

   // Dynamic cone rotation
   renderer::LightRotationMode rotationMode = renderer::LightRotationMode::None;
   float rotationSpeed = 45.0f;
   float sweepAngle = 45.0f;

   // Elevated / mounted direct light options
   float lightElevation = 0.0f;
   float lightRadius = 350.0f;
   bool ignoreHostOccluder = false;

   [[nodiscard]] bool
   HasCone() const
   {
      return std::isfinite(coneAngle) && coneAngle < 359.5f;
   }

   [[nodiscard]] bool
   UsesDirectLightPass() const
   {
      if (!std::isfinite(strength) || strength <= 0.0f)
      {
         return false;
      }
      return ignoreHostOccluder || (std::isfinite(lightElevation) && lightElevation > 0.001f);
   }

   [[nodiscard]] bool
   HasDynamicLight() const
   {
      if (!std::isfinite(strength) || strength <= 0.0f)
      {
         return false;
      }
      return emitterMode != renderer::LightEmitterMode::Static
             || (HasCone() && rotationMode != renderer::LightRotationMode::None);
   }

   [[nodiscard]] renderer::LightingMaterial
   ToLightingMaterial(bool enabled = true) const;

   [[nodiscard]] static LightEmitterParams
   FromLightingMaterial(const renderer::LightingMaterial& material);
};

[[nodiscard]] LightEmitterParams
SanitizeLightEmitterParams(LightEmitterParams params);

struct SoundEmitterParams
{
   std::string clipPath;
   audio::AudioBus bus = audio::AudioBus::SFX;
   SoundTrigger trigger = SoundTrigger::Continuous;
   bool loop = true;
   bool spatial = true;
   bool autoPlay = true;
   float volume = 1.0f;
   float pitch = 1.0f;
   float pitchJitter = 0.0f;
   float minDistance = 96.0f;
   float maxDistance = 900.0f;
   float rolloff = 1.0f;
   float fadeTime = 0.5f;

   [[nodiscard]] audio::OneShotParams
   ToOneShotParams() const;
};

[[nodiscard]] SoundEmitterParams
SanitizeSoundEmitterParams(SoundEmitterParams params);

// Configuration shared between standalone level emitters and emitters attached to a GameObject.
struct EmitterSpec
{
   static constexpr glm::vec2 MIN_SIZE = {4.0f, 4.0f};
   static constexpr glm::vec2 MAX_SIZE = {2048.0f, 2048.0f};

   std::string name = "Light Emitter";
   EmitterKind kind = EmitterKind::Light;
   bool enabled = true;

   // Local transform relative to host GameObject (unused for standalone emitters).
   glm::vec2 localOffset = {0.0f, 0.0f};
   float localRotationDeg = 0.0f;

   // World-space emitter quad footprint for Radiance Cascades emission.
   glm::vec2 size = {24.0f, 24.0f};

   // Spatial region configuration (Point by default; Circle/Rectangle for regional emitters).
   EmitterRegion region = {};

   // Type-specific payloads
   LightEmitterParams light = {};
   SoundEmitterParams sound = {};
};

[[nodiscard]] EmitterSpec
SanitizeEmitterSpec(EmitterSpec spec);

[[nodiscard]] EmitterSpec
MakeDefaultStandaloneLightSpec();

[[nodiscard]] EmitterSpec
MakeDefaultAttachedLightSpec();

[[nodiscard]] EmitterSpec
MakeDefaultStandaloneSoundSpec();

[[nodiscard]] EmitterSpec
MakeDefaultRegionalMusicSpec();

[[nodiscard]] EmitterSpec
MakeDefaultAttachedSoundSpec();

[[nodiscard]] bool
EmitterRegionsEqual(const EmitterRegion& a, const EmitterRegion& b, float eps = 1e-5f);

[[nodiscard]] bool
LightEmitterParamsEqual(const LightEmitterParams& a, const LightEmitterParams& b, float eps = 1e-5f);

[[nodiscard]] bool
SoundEmitterParamsEqual(const SoundEmitterParams& a, const SoundEmitterParams& b, float eps = 1e-5f);

[[nodiscard]] bool
EmitterSpecsEqual(const EmitterSpec& a, const EmitterSpec& b, float eps = 1e-5f);

// Evaluates effective volume gain and stereo pan for a Sound emitter (point or regional).
[[nodiscard]] audio::SpatialAudioMix
EvaluateSoundEmitterMix(const glm::vec2& emitterPos, float emitterRotationRad,
                        const glm::vec2& listenerPos, const EmitterSpec& spec);

struct WorldEmitterTransform
{
   glm::vec2 position = {};
   float rotationRad = 0.0f;
};

// Transforms an emitter's local offset and local rotation into world space relative to a host
// GameObject positioned at 'hostPosition' facing 'hostFacingRad' (sprite rotation + forward offset).
[[nodiscard]] WorldEmitterTransform
ComputeAttachedWorldTransform(const glm::vec2& hostPosition, float hostFacingRad,
                              const glm::vec2& localOffset, float localRotationDeg);

// Runtime instance of an emitter attached to a GameObject (e.g., flashlight, torch, headlights).
class AttachedEmitter
{
 public:
   AttachedEmitter() = default;
   explicit AttachedEmitter(EmitterSpec spec);

   [[nodiscard]] const EmitterSpec&
   GetSpec() const
   {
      return spec_;
   }

   EmitterSpec&
   GetSpecMutable()
   {
      return spec_;
   }

   void
   SetSpec(const EmitterSpec& spec);

   [[nodiscard]] float
   GetLightTime() const
   {
      return currentState_.lightTime;
   }

   [[nodiscard]] bool
   HasDynamicLight() const;

   [[nodiscard]] WorldEmitterTransform
   ComputeWorldTransform(const glm::vec2& hostPosition, float hostFacingRad) const;

   void
   Update(float dtSeconds, bool isReverse);

   void
   UpdatePreview(float dtSeconds);

   void
   ResetDynamicLight();

   void
   Render(const glm::vec2& hostPosition, float hostFacingRad, bool hostVisible);

   void
   UpdateAudio(const glm::vec2& hostPosition, float hostFacingRad, const glm::vec2& listenerPos,
               float dtSeconds, bool active, bool isReverse);

   void
   TriggerSound(const glm::vec2& hostPosition, float hostFacingRad) const;

   void
   ReleaseRenderResources();

   void
   ReleaseAudioResources();

 private:
   struct State
   {
      float lightTime = 0.0f;
   };

   EmitterSpec spec_ = MakeDefaultAttachedLightSpec();
   State currentState_ = {};
   StateList< State > history_ = {};
   renderer::LightRenderSlot renderSlot_;
   audio::SoundVoiceSlot soundSlot_;
};

// Standalone (or regional) emitter living directly in a Level without requiring any texture/sprite.
class Emitter : public Object
{
 public:
   Emitter() = default;
   explicit Emitter(const glm::vec2& position,
                    const EmitterSpec& spec = MakeDefaultStandaloneLightSpec());

   void
   Setup(const glm::vec2& position, const EmitterSpec& spec = MakeDefaultStandaloneLightSpec());

   void
   SetupWithID(Object::ID forcedID, const glm::vec2& position,
               const EmitterSpec& spec = MakeDefaultStandaloneLightSpec());

   [[nodiscard]] const std::string&
   GetName() const
   {
      return spec_.name;
   }

   void
   SetName(const std::string& name)
   {
      spec_.name = name;
   }

   [[nodiscard]] EmitterKind
   GetKind() const
   {
      return spec_.kind;
   }

   void
   SetKind(EmitterKind kind)
   {
      spec_.kind = kind;
   }

   [[nodiscard]] bool
   IsEnabled() const
   {
      return spec_.enabled;
   }

   void
   SetEnabled(bool enabled)
   {
      spec_.enabled = enabled;
   }

   [[nodiscard]] glm::vec2
   GetPosition() const
   {
      return currentState_.position;
   }

   void
   SetPosition(const glm::vec2& position);

   void
   Move(const glm::vec2& delta);

   [[nodiscard]] float
   GetRotation(renderer::RotationType type = renderer::RotationType::radians) const;

   void
   Rotate(float angle, bool cumulative = false,
          renderer::RotationType type = renderer::RotationType::radians);

   [[nodiscard]] glm::vec2
   GetSize() const
   {
      return spec_.size;
   }

   void
   SetSize(const glm::vec2& size);

   void
   Scale(const glm::vec2& value, bool cumulative = false);

   [[nodiscard]] const EmitterSpec&
   GetSpec() const
   {
      return spec_;
   }

   EmitterSpec&
   GetSpecMutable()
   {
      return spec_;
   }

   void
   SetSpec(const EmitterSpec& spec);

   [[nodiscard]] const LightEmitterParams&
   GetLightParams() const
   {
      return spec_.light;
   }

   void
   SetLightParams(const LightEmitterParams& params);

   [[nodiscard]] const SoundEmitterParams&
   GetSoundParams() const
   {
      return spec_.sound;
   }

   void
   SetSoundParams(const SoundEmitterParams& params);

   [[nodiscard]] const EmitterRegion&
   GetRegion() const
   {
      return spec_.region;
   }

   void
   SetRegion(const EmitterRegion& region);

   [[nodiscard]] float
   GetLightTime() const
   {
      return currentState_.lightTime;
   }

   [[nodiscard]] bool
   HasDynamicLight() const;

   void
   Update(float dtSeconds, bool isReverse);

   void
   UpdateDynamicLightPreview(float dtSeconds);

   void
   ResetDynamicLight();

   void
   Render();

   void
   UpdateAudio(const glm::vec2& listenerPos, float dtSeconds, bool active, bool isReverse);

   void
   TriggerSound() const;

   void
   ReleaseRenderResources();

   void
   ReleaseAudioResources();

   [[nodiscard]] float
   GetPickRadius() const;

   [[nodiscard]] bool
   ContainsPoint(const glm::vec2& worldPoint) const;

   [[nodiscard]] std::array< glm::vec2, 4 >
   GetTransformedRectangle() const;

   std::string editorGroup_ = "Default";

 private:
   struct State
   {
      glm::vec2 position = {};
      float rotationRad = 0.0f;
      float lightTime = 0.0f;
   };

   EmitterSpec spec_ = MakeDefaultStandaloneLightSpec();
   State currentState_ = {};
   StateList< State > history_ = {};
   renderer::LightRenderSlot renderSlot_;
   audio::SoundVoiceSlot soundSlot_;
};

} // namespace looper
