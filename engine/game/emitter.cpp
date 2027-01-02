#include "emitter.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace looper {
namespace {

[[nodiscard]] bool
NearEqual(float a, float b, float eps)
{
   return std::abs(a - b) <= eps;
}

[[nodiscard]] glm::vec2
RotateVec2(const glm::vec2& v, float angleRad)
{
   const float c = std::cos(angleRad);
   const float s = std::sin(angleRad);
   return {(c * v.x) - (s * v.y), (s * v.x) + (c * v.y)};
}

} // namespace

float
EmitterRegion::SignedDistance(const glm::vec2& emitterPos, float emitterRotationRad,
                              const glm::vec2& queryPoint) const
{
   const auto safe = SanitizeEmitterRegion(*this);
   const glm::vec2 delta = queryPoint - emitterPos;

   switch (safe.shape)
   {
      case EmitterRegionShape::Point:
         return glm::length(delta);

      case EmitterRegionShape::Circle:
         return glm::length(delta) - safe.radius;

      case EmitterRegionShape::Rectangle: {
         const glm::vec2 local = RotateVec2(delta, -emitterRotationRad);
         const glm::vec2 d = glm::abs(local) - safe.halfExtents;
         const float outside = glm::length(glm::max(d, glm::vec2(0.0f)));
         const float inside = std::min(std::max(d.x, d.y), 0.0f);
         return outside + inside;
      }
   }

   return glm::length(delta);
}

bool
EmitterRegion::ContainsPoint(const glm::vec2& emitterPos, float emitterRotationRad,
                             const glm::vec2& queryPoint) const
{
   return SignedDistance(emitterPos, emitterRotationRad, queryPoint) <= 0.0f;
}

float
EmitterRegion::EvaluateWeight(const glm::vec2& emitterPos, float emitterRotationRad,
                              const glm::vec2& queryPoint) const
{
   const auto safe = SanitizeEmitterRegion(*this);
   const float dist = SignedDistance(emitterPos, emitterRotationRad, queryPoint);
   if (dist <= 0.0f)
   {
      return 1.0f;
   }
   if (safe.falloff <= 1e-4f || dist >= safe.falloff)
   {
      return 0.0f;
   }
   const float t = 1.0f - (dist / safe.falloff);
   return t * t * (3.0f - (2.0f * t));
}

EmitterRegion
SanitizeEmitterRegion(EmitterRegion region)
{
   region.radius = renderer::FiniteClamp(region.radius, 1.0f, 32768.0f, 256.0f);
   region.halfExtents.x = renderer::FiniteClamp(region.halfExtents.x, 1.0f, 32768.0f, 128.0f);
   region.halfExtents.y = renderer::FiniteClamp(region.halfExtents.y, 1.0f, 32768.0f, 128.0f);
   region.falloff = renderer::FiniteClamp(region.falloff, 0.0f, 16384.0f, 64.0f);
   return region;
}

renderer::LightingMaterial
LightEmitterParams::ToLightingMaterial(bool enabled) const
{
   const auto safe = SanitizeLightEmitterParams(*this);
   renderer::LightingMaterial mat;
   mat.emissionColor = safe.color;
   mat.emissionStrength = enabled ? safe.strength : 0.0f;
   mat.opacity = 0.0f;
   mat.receivesLight = false;
   mat.hideSprite = true;

   mat.emitterMode = safe.emitterMode;
   mat.onDuration = safe.onDuration;
   mat.offDuration = safe.offDuration;
   mat.fadeDuration = safe.fadeDuration;
   mat.phaseOffset = safe.phaseOffset;
   mat.minIntensity = safe.minIntensity;
   mat.pulseSpeed = safe.pulseSpeed;

   mat.coneAngle = safe.coneAngle;
   mat.coneSoftness = safe.coneSoftness;
   mat.coneDirection = 0.0f;

   mat.rotationMode = safe.rotationMode;
   mat.rotationSpeed = safe.rotationSpeed;
   mat.sweepAngle = safe.sweepAngle;

   mat.lightElevation = safe.lightElevation;
   mat.lightRadius = safe.lightRadius;
   mat.ignoreHostOccluder = safe.ignoreHostOccluder;
   return mat;
}

LightEmitterParams
LightEmitterParams::FromLightingMaterial(const renderer::LightingMaterial& material)
{
   const auto mat = renderer::SanitizeLighting(material);
   LightEmitterParams params;
   params.color = mat.emissionColor;
   params.strength = mat.emissionStrength;
   params.emitterMode = mat.emitterMode;
   params.onDuration = mat.onDuration;
   params.offDuration = mat.offDuration;
   params.fadeDuration = mat.fadeDuration;
   params.phaseOffset = mat.phaseOffset;
   params.minIntensity = mat.minIntensity;
   params.pulseSpeed = mat.pulseSpeed;
   params.coneAngle = mat.coneAngle;
   params.coneSoftness = mat.coneSoftness;
   params.rotationMode = mat.rotationMode;
   params.rotationSpeed = mat.rotationSpeed;
   params.sweepAngle = mat.sweepAngle;
   params.lightElevation = mat.lightElevation;
   params.lightRadius = mat.lightRadius;
   params.ignoreHostOccluder = mat.ignoreHostOccluder;
   return SanitizeLightEmitterParams(params);
}

LightEmitterParams
SanitizeLightEmitterParams(LightEmitterParams params)
{
   params.color.x = renderer::FiniteClamp(params.color.x, 0.0f, 1.0f, 1.0f);
   params.color.y = renderer::FiniteClamp(params.color.y, 0.0f, 1.0f, 1.0f);
   params.color.z = renderer::FiniteClamp(params.color.z, 0.0f, 1.0f, 1.0f);
   params.strength = renderer::FiniteClamp(params.strength, 0.0f, 100.0f, 6.0f);
   params.onDuration = renderer::FiniteClamp(params.onDuration, 0.0f, 3600.0f, 2.0f);
   params.offDuration = renderer::FiniteClamp(params.offDuration, 0.0f, 3600.0f, 1.0f);
   params.fadeDuration = renderer::FiniteClamp(params.fadeDuration, 0.0f, 60.0f, 0.0f);
   params.phaseOffset = renderer::FiniteClamp(params.phaseOffset, -3600.0f, 3600.0f, 0.0f);
   params.minIntensity = renderer::FiniteClamp(params.minIntensity, 0.0f, 1.0f, 0.0f);
   params.pulseSpeed = renderer::FiniteClamp(params.pulseSpeed, 0.05f, 20.0f, 1.0f);
   params.coneAngle = renderer::FiniteClamp(params.coneAngle, 1.0f, 360.0f, 360.0f);
   params.coneSoftness = renderer::FiniteClamp(params.coneSoftness, 0.0f, 1.0f, 0.25f);
   params.rotationSpeed = renderer::FiniteClamp(params.rotationSpeed, -720.0f, 720.0f, 45.0f);
   params.sweepAngle = renderer::FiniteClamp(params.sweepAngle, 1.0f, 180.0f, 45.0f);
   params.lightElevation = renderer::FiniteClamp(params.lightElevation, 0.0f, 1.0f, 0.0f);
   params.lightRadius = renderer::FiniteClamp(params.lightRadius, 10.0f, 8000.0f, 350.0f);
   return params;
}

audio::OneShotParams
SoundEmitterParams::ToOneShotParams() const
{
   const auto safe = SanitizeSoundEmitterParams(*this);
   return {
      .bus = safe.bus,
      .volume = safe.volume,
      .pitch = safe.pitch,
      .pitchJitter = safe.pitchJitter,
      .minDistance = safe.minDistance,
      .maxDistance = safe.maxDistance,
      .rolloff = safe.rolloff,
      .spatial = safe.spatial,
   };
}

SoundEmitterParams
SanitizeSoundEmitterParams(SoundEmitterParams params)
{
   params.volume = renderer::FiniteClamp(params.volume, 0.0f, 2.0f, 1.0f);
   params.pitch = renderer::FiniteClamp(params.pitch, 0.25f, 4.0f, 1.0f);
   params.pitchJitter = renderer::FiniteClamp(params.pitchJitter, 0.0f, 0.5f, 0.0f);
   params.minDistance = renderer::FiniteClamp(params.minDistance, 1.0f, 16384.0f, 96.0f);
   params.maxDistance =
      renderer::FiniteClamp(params.maxDistance, params.minDistance + 1.0f, 32768.0f,
                            std::max(params.minDistance + 1.0f, 900.0f));
   params.rolloff = renderer::FiniteClamp(params.rolloff, 0.1f, 8.0f, 1.0f);
   params.fadeTime = renderer::FiniteClamp(params.fadeTime, 0.0f, 30.0f, 0.5f);
   return params;
}

EmitterSpec
SanitizeEmitterSpec(EmitterSpec spec)
{
   if (spec.name.empty())
   {
      spec.name = (spec.kind == EmitterKind::Sound) ? "Sound Emitter" : "Light Emitter";
   }
   spec.localOffset.x = renderer::FiniteClamp(spec.localOffset.x, -8192.0f, 8192.0f, 0.0f);
   spec.localOffset.y = renderer::FiniteClamp(spec.localOffset.y, -8192.0f, 8192.0f, 0.0f);
   spec.localRotationDeg = renderer::FiniteClamp(spec.localRotationDeg, -360.0f, 360.0f, 0.0f);
   spec.size.x =
      renderer::FiniteClamp(spec.size.x, EmitterSpec::MIN_SIZE.x, EmitterSpec::MAX_SIZE.x, 24.0f);
   spec.size.y =
      renderer::FiniteClamp(spec.size.y, EmitterSpec::MIN_SIZE.y, EmitterSpec::MAX_SIZE.y, 24.0f);
   spec.region = SanitizeEmitterRegion(spec.region);
   spec.light = SanitizeLightEmitterParams(spec.light);
   spec.sound = SanitizeSoundEmitterParams(spec.sound);
   return spec;
}

EmitterSpec
MakeDefaultStandaloneLightSpec()
{
   EmitterSpec spec;
   spec.name = "Light Emitter";
   spec.kind = EmitterKind::Light;
   spec.enabled = true;
   spec.size = {24.0f, 24.0f};
   spec.light.color = {1.0f, 0.92f, 0.78f};
   spec.light.strength = 6.0f;
   spec.light.ignoreHostOccluder = false;
   return spec;
}

EmitterSpec
MakeDefaultAttachedLightSpec()
{
   EmitterSpec spec;
   spec.name = "Light Emitter";
   spec.kind = EmitterKind::Light;
   spec.enabled = true;
   spec.localOffset = {0.0f, 0.0f};
   spec.localRotationDeg = 0.0f;
   spec.size = {16.0f, 16.0f};
   spec.light.color = {1.0f, 0.92f, 0.78f};
   spec.light.strength = 5.0f;
   spec.light.lightRadius = 420.0f;
   // Attached lights (torches, flashlights, headlights) default to ignoring the host sprite
   // occluder so they illuminate forward without getting self-shadowed by the carrier.
   spec.light.ignoreHostOccluder = true;
   return spec;
}

EmitterSpec
MakeDefaultStandaloneSoundSpec()
{
   EmitterSpec spec;
   spec.name = "Sound Emitter";
   spec.kind = EmitterKind::Sound;
   spec.enabled = true;
   spec.size = {24.0f, 24.0f};
   spec.sound.clipPath = "ambient/hum_loop.wav";
   spec.sound.bus = audio::AudioBus::Ambient;
   spec.sound.trigger = SoundTrigger::Continuous;
   spec.sound.loop = true;
   spec.sound.spatial = true;
   spec.sound.autoPlay = true;
   spec.sound.volume = 0.75f;
   spec.sound.minDistance = 96.0f;
   spec.sound.maxDistance = 800.0f;
   spec.sound.fadeTime = 0.4f;
   return spec;
}

EmitterSpec
MakeDefaultRegionalMusicSpec()
{
   EmitterSpec spec;
   spec.name = "Music Zone";
   spec.kind = EmitterKind::Sound;
   spec.enabled = true;
   spec.size = {32.0f, 32.0f};
   spec.region.shape = EmitterRegionShape::Rectangle;
   spec.region.halfExtents = {320.0f, 240.0f};
   spec.region.falloff = 128.0f;
   spec.sound.clipPath = "music/relay_district_loop.wav";
   spec.sound.bus = audio::AudioBus::Music;
   spec.sound.trigger = SoundTrigger::Continuous;
   spec.sound.loop = true;
   spec.sound.spatial = false;
   spec.sound.autoPlay = true;
   spec.sound.volume = 0.65f;
   spec.sound.fadeTime = 1.25f;
   return spec;
}

EmitterSpec
MakeDefaultAttachedSoundSpec()
{
   EmitterSpec spec;
   spec.name = "Sound Emitter";
   spec.kind = EmitterKind::Sound;
   spec.enabled = true;
   spec.localOffset = {0.0f, 0.0f};
   spec.localRotationDeg = 0.0f;
   spec.size = {16.0f, 16.0f};
   spec.sound.clipPath = "sfx/kestrel_shot.wav";
   spec.sound.bus = audio::AudioBus::SFX;
   spec.sound.trigger = SoundTrigger::OnShot;
   spec.sound.loop = false;
   spec.sound.spatial = true;
   spec.sound.autoPlay = false;
   spec.sound.volume = 0.9f;
   spec.sound.pitchJitter = 0.05f;
   spec.sound.minDistance = 120.0f;
   spec.sound.maxDistance = 1400.0f;
   spec.sound.fadeTime = 0.1f;
   return spec;
}

bool
EmitterRegionsEqual(const EmitterRegion& a, const EmitterRegion& b, float eps)
{
   return a.shape == b.shape && NearEqual(a.radius, b.radius, eps)
          && NearEqual(a.halfExtents.x, b.halfExtents.x, eps)
          && NearEqual(a.halfExtents.y, b.halfExtents.y, eps)
          && NearEqual(a.falloff, b.falloff, eps);
}

bool
LightEmitterParamsEqual(const LightEmitterParams& a, const LightEmitterParams& b, float eps)
{
   return NearEqual(a.color.x, b.color.x, eps) && NearEqual(a.color.y, b.color.y, eps)
          && NearEqual(a.color.z, b.color.z, eps) && NearEqual(a.strength, b.strength, eps)
          && a.emitterMode == b.emitterMode && NearEqual(a.onDuration, b.onDuration, eps)
          && NearEqual(a.offDuration, b.offDuration, eps)
          && NearEqual(a.fadeDuration, b.fadeDuration, eps)
          && NearEqual(a.phaseOffset, b.phaseOffset, eps)
          && NearEqual(a.minIntensity, b.minIntensity, eps)
          && NearEqual(a.pulseSpeed, b.pulseSpeed, eps) && NearEqual(a.coneAngle, b.coneAngle, eps)
          && NearEqual(a.coneSoftness, b.coneSoftness, eps) && a.rotationMode == b.rotationMode
          && NearEqual(a.rotationSpeed, b.rotationSpeed, eps)
          && NearEqual(a.sweepAngle, b.sweepAngle, eps)
          && NearEqual(a.lightElevation, b.lightElevation, eps)
          && NearEqual(a.lightRadius, b.lightRadius, eps)
          && a.ignoreHostOccluder == b.ignoreHostOccluder;
}

bool
SoundEmitterParamsEqual(const SoundEmitterParams& a, const SoundEmitterParams& b, float eps)
{
   if (a.clipPath != b.clipPath || a.bus != b.bus || a.trigger != b.trigger || a.loop != b.loop
       || a.spatial != b.spatial || a.autoPlay != b.autoPlay || !NearEqual(a.volume, b.volume, eps)
       || !NearEqual(a.pitch, b.pitch, eps) || !NearEqual(a.pitchJitter, b.pitchJitter, eps)
       || !NearEqual(a.fadeTime, b.fadeTime, eps))
   {
      return false;
   }
   if (a.spatial)
   {
      return NearEqual(a.minDistance, b.minDistance, eps)
             && NearEqual(a.maxDistance, b.maxDistance, eps)
             && NearEqual(a.rolloff, b.rolloff, eps);
   }
   return true;
}

bool
EmitterSpecsEqual(const EmitterSpec& a, const EmitterSpec& b, float eps)
{
   if (a.name != b.name || a.kind != b.kind || a.enabled != b.enabled
       || !NearEqual(a.localOffset.x, b.localOffset.x, eps)
       || !NearEqual(a.localOffset.y, b.localOffset.y, eps)
       || !NearEqual(a.localRotationDeg, b.localRotationDeg, eps)
       || !NearEqual(a.size.x, b.size.x, eps) || !NearEqual(a.size.y, b.size.y, eps)
       || !EmitterRegionsEqual(a.region, b.region, eps))
   {
      return false;
   }
   if (a.kind == EmitterKind::Sound)
   {
      return SoundEmitterParamsEqual(a.sound, b.sound, eps);
   }
   return LightEmitterParamsEqual(a.light, b.light, eps);
}

audio::SpatialAudioMix
EvaluateSoundEmitterMix(const glm::vec2& emitterPos, float emitterRotationRad,
                        const glm::vec2& listenerPos, const EmitterSpec& spec)
{
   if (!spec.enabled || spec.kind != EmitterKind::Sound || spec.sound.clipPath.empty())
   {
      return {.gain = 0.0f, .pan = 0.0f};
   }

   const auto safeSound = SanitizeSoundEmitterParams(spec.sound);
   if (spec.region.IsRegional())
   {
      const float weight = spec.region.EvaluateWeight(emitterPos, emitterRotationRad, listenerPos);
      if (weight <= 0.0f)
      {
         return {.gain = 0.0f, .pan = 0.0f};
      }
      float pan = 0.0f;
      if (safeSound.spatial)
      {
         const float span =
            (spec.region.shape == EmitterRegionShape::Circle)
               ? std::max(spec.region.radius + spec.region.falloff, 64.0f)
               : std::max(std::max(spec.region.halfExtents.x, spec.region.halfExtents.y)
                             + spec.region.falloff,
                          64.0f);
         pan = std::clamp((emitterPos.x - listenerPos.x) / span, -0.75f, 0.75f);
      }
      return {.gain = safeSound.volume * weight, .pan = pan};
   }

   const auto pointMix =
      audio::ComputePointSpatialMix(emitterPos, listenerPos, safeSound.minDistance,
                                    safeSound.maxDistance, safeSound.rolloff, safeSound.spatial);
   return {.gain = safeSound.volume * pointMix.gain, .pan = pointMix.pan};
}

WorldEmitterTransform
ComputeAttachedWorldTransform(const glm::vec2& hostPosition, float hostFacingRad,
                              const glm::vec2& localOffset, float localRotationDeg)
{
   const float safeFacing = std::isfinite(hostFacingRad) ? hostFacingRad : 0.0f;
   const float safeLocalRot = std::isfinite(localRotationDeg) ? localRotationDeg : 0.0f;
   return {
      .position = hostPosition + RotateVec2(localOffset, safeFacing),
      .rotationRad = safeFacing + glm::radians(safeLocalRot),
   };
}

AttachedEmitter::AttachedEmitter(EmitterSpec spec) : spec_(SanitizeEmitterSpec(std::move(spec)))
{
}

void
AttachedEmitter::SetSpec(const EmitterSpec& spec)
{
   spec_ = SanitizeEmitterSpec(spec);
}

bool
AttachedEmitter::HasDynamicLight() const
{
   return spec_.enabled && spec_.kind == EmitterKind::Light && spec_.light.HasDynamicLight();
}

WorldEmitterTransform
AttachedEmitter::ComputeWorldTransform(const glm::vec2& hostPosition, float hostFacingRad) const
{
   return ComputeAttachedWorldTransform(hostPosition, hostFacingRad, spec_.localOffset,
                                        spec_.localRotationDeg);
}

void
AttachedEmitter::Update(float dtSeconds, bool isReverse)
{
   if (isReverse)
   {
      if (history_.GetNumFrames() > 0)
      {
         currentState_ = history_.GetLastState();
      }
      return;
   }

   history_.PushState(currentState_);
   if (HasDynamicLight() && std::isfinite(dtSeconds) && dtSeconds != 0.0f)
   {
      currentState_.lightTime += dtSeconds;
   }
}

void
AttachedEmitter::UpdatePreview(float dtSeconds)
{
   if (HasDynamicLight() && std::isfinite(dtSeconds) && dtSeconds != 0.0f)
   {
      currentState_.lightTime += dtSeconds;
   }
}

void
AttachedEmitter::ResetDynamicLight()
{
   currentState_.lightTime = 0.0f;
}

void
AttachedEmitter::Render(const glm::vec2& hostPosition, float hostFacingRad, bool hostVisible)
{
   const bool active = hostVisible && spec_.enabled && spec_.kind == EmitterKind::Light;
   if (!active)
   {
      renderSlot_.Release();
      return;
   }

   const auto world = ComputeWorldTransform(hostPosition, hostFacingRad);
   renderSlot_.Sync(world.position, spec_.size, world.rotationRad,
                    spec_.light.ToLightingMaterial(true), currentState_.lightTime, true);
}

void
AttachedEmitter::UpdateAudio(const glm::vec2& hostPosition, float hostFacingRad,
                             const glm::vec2& listenerPos, float dtSeconds, bool active,
                             bool isReverse)
{
   const bool shouldStream = active && spec_.enabled && spec_.kind == EmitterKind::Sound
                             && spec_.sound.trigger == SoundTrigger::Continuous
                             && spec_.sound.autoPlay && !spec_.sound.clipPath.empty();
   if (!shouldStream)
   {
      soundSlot_.Sync(spec_.sound.clipPath, spec_.sound.bus, 0.0f, 0.0f, spec_.sound.pitch,
                      spec_.sound.loop, spec_.sound.fadeTime, dtSeconds, false);
      return;
   }

   const auto world = ComputeWorldTransform(hostPosition, hostFacingRad);
   const auto mix = EvaluateSoundEmitterMix(world.position, world.rotationRad, listenerPos, spec_);
   const float rewindScale = isReverse ? 0.25f : 1.0f;
   const float effectivePitch = isReverse ? std::max(0.5f, spec_.sound.pitch * 0.75f) : spec_.sound.pitch;
   soundSlot_.Sync(spec_.sound.clipPath, spec_.sound.bus, mix.gain * rewindScale, mix.pan,
                   effectivePitch, spec_.sound.loop, spec_.sound.fadeTime, dtSeconds,
                   mix.gain > 0.001f);
}

void
AttachedEmitter::TriggerSound(const glm::vec2& hostPosition, float hostFacingRad) const
{
   if (!spec_.enabled || spec_.kind != EmitterKind::Sound || spec_.sound.clipPath.empty())
   {
      return;
   }
   const auto world = ComputeWorldTransform(hostPosition, hostFacingRad);
   audio::AudioEngine::PlayOneShot(spec_.sound.clipPath, world.position,
                                   spec_.sound.ToOneShotParams());
}

void
AttachedEmitter::ReleaseRenderResources()
{
   renderSlot_.Release();
}

void
AttachedEmitter::ReleaseAudioResources()
{
   soundSlot_.Release();
}

Emitter::Emitter(const glm::vec2& position, const EmitterSpec& spec)
   : Object(ObjectType::EMITTER),
     spec_(SanitizeEmitterSpec(spec)),
     currentState_{.position = position, .rotationRad = 0.0f, .lightTime = 0.0f}
{
}

void
Emitter::Setup(const glm::vec2& position, const EmitterSpec& spec)
{
   ReleaseRenderResources();
   Object::Setup(ObjectType::EMITTER);
   spec_ = SanitizeEmitterSpec(spec);
   currentState_ = {
      .position = position,
      .rotationRad = 0.0f,
      .lightTime = 0.0f,
   };
   history_ = {};
   editorGroup_ = "Default";
}

void
Emitter::SetupWithID(Object::ID forcedID, const glm::vec2& position, const EmitterSpec& spec)
{
   Setup(position, spec);
   SetID(forcedID);
}

void
Emitter::SetPosition(const glm::vec2& position)
{
   currentState_.position = position;
}

void
Emitter::Move(const glm::vec2& delta)
{
   currentState_.position += delta;
}

float
Emitter::GetRotation(renderer::RotationType type) const
{
   return type == renderer::RotationType::degrees ? glm::degrees(currentState_.rotationRad)
                                                  : currentState_.rotationRad;
}

void
Emitter::Rotate(float angle, bool cumulative, renderer::RotationType type)
{
   const float radians = (type == renderer::RotationType::degrees) ? glm::radians(angle) : angle;
   const float next = cumulative ? (currentState_.rotationRad + radians) : radians;
   currentState_.rotationRad =
      std::clamp(next, -2.0f * std::numbers::pi_v< float >, 2.0f * std::numbers::pi_v< float >);
}

void
Emitter::SetSize(const glm::vec2& size)
{
   spec_.size.x =
      renderer::FiniteClamp(size.x, EmitterSpec::MIN_SIZE.x, EmitterSpec::MAX_SIZE.x, 24.0f);
   spec_.size.y =
      renderer::FiniteClamp(size.y, EmitterSpec::MIN_SIZE.y, EmitterSpec::MAX_SIZE.y, 24.0f);
}

void
Emitter::Scale(const glm::vec2& value, bool cumulative)
{
   SetSize(cumulative ? (spec_.size + value) : value);
}

void
Emitter::SetSpec(const EmitterSpec& spec)
{
   spec_ = SanitizeEmitterSpec(spec);
}

void
Emitter::SetLightParams(const LightEmitterParams& params)
{
   spec_.light = SanitizeLightEmitterParams(params);
}

void
Emitter::SetSoundParams(const SoundEmitterParams& params)
{
   spec_.sound = SanitizeSoundEmitterParams(params);
}

void
Emitter::SetRegion(const EmitterRegion& region)
{
   spec_.region = SanitizeEmitterRegion(region);
}

bool
Emitter::HasDynamicLight() const
{
   return spec_.enabled && spec_.kind == EmitterKind::Light && spec_.light.HasDynamicLight();
}

void
Emitter::Update(float dtSeconds, bool isReverse)
{
   if (isReverse)
   {
      if (history_.GetNumFrames() > 0)
      {
         currentState_ = history_.GetLastState();
      }
      return;
   }

   history_.PushState(currentState_);
   if (HasDynamicLight() && std::isfinite(dtSeconds) && dtSeconds != 0.0f)
   {
      currentState_.lightTime += dtSeconds;
   }
}

void
Emitter::UpdateDynamicLightPreview(float dtSeconds)
{
   if (HasDynamicLight() && std::isfinite(dtSeconds) && dtSeconds != 0.0f)
   {
      currentState_.lightTime += dtSeconds;
   }
}

void
Emitter::ResetDynamicLight()
{
   currentState_.lightTime = 0.0f;
}

void
Emitter::Render()
{
   const bool active = spec_.enabled && spec_.kind == EmitterKind::Light;
   if (!active)
   {
      renderSlot_.Release();
      return;
   }

   renderSlot_.Sync(currentState_.position, spec_.size, currentState_.rotationRad,
                    spec_.light.ToLightingMaterial(true), currentState_.lightTime, true);
}

void
Emitter::UpdateAudio(const glm::vec2& listenerPos, float dtSeconds, bool active, bool isReverse)
{
   const bool shouldStream = active && spec_.enabled && spec_.kind == EmitterKind::Sound
                             && spec_.sound.trigger == SoundTrigger::Continuous
                             && spec_.sound.autoPlay && !spec_.sound.clipPath.empty();
   if (!shouldStream)
   {
      soundSlot_.Sync(spec_.sound.clipPath, spec_.sound.bus, 0.0f, 0.0f, spec_.sound.pitch,
                      spec_.sound.loop, spec_.sound.fadeTime, dtSeconds, false);
      return;
   }

   const auto mix =
      EvaluateSoundEmitterMix(currentState_.position, currentState_.rotationRad, listenerPos, spec_);
   const float rewindScale = isReverse ? 0.35f : 1.0f;
   const float effectivePitch = isReverse ? std::max(0.5f, spec_.sound.pitch * 0.8f) : spec_.sound.pitch;
   soundSlot_.Sync(spec_.sound.clipPath, spec_.sound.bus, mix.gain * rewindScale, mix.pan,
                   effectivePitch, spec_.sound.loop, spec_.sound.fadeTime, dtSeconds,
                   mix.gain > 0.001f);
}

void
Emitter::TriggerSound() const
{
   if (!spec_.enabled || spec_.kind != EmitterKind::Sound || spec_.sound.clipPath.empty())
   {
      return;
   }
   audio::AudioEngine::PlayOneShot(spec_.sound.clipPath, currentState_.position,
                                   spec_.sound.ToOneShotParams());
}

void
Emitter::ReleaseRenderResources()
{
   renderSlot_.Release();
}

void
Emitter::ReleaseAudioResources()
{
   soundSlot_.Release();
}

float
Emitter::GetPickRadius() const
{
   return std::max({20.0f, spec_.size.x * 0.5f, spec_.size.y * 0.5f});
}

bool
Emitter::ContainsPoint(const glm::vec2& worldPoint) const
{
   const glm::vec2 local = RotateVec2(worldPoint - currentState_.position, -currentState_.rotationRad);
   const glm::vec2 half = glm::max(spec_.size * 0.5f, glm::vec2(20.0f, 20.0f));
   return std::abs(local.x) <= half.x && std::abs(local.y) <= half.y;
}

std::array< glm::vec2, 4 >
Emitter::GetTransformedRectangle() const
{
   const glm::vec2 half = glm::max(spec_.size * 0.5f, glm::vec2(12.0f, 12.0f));
   const glm::vec2 pos = currentState_.position;
   const float rot = currentState_.rotationRad;
   return {
      pos + RotateVec2({half.x, half.y}, rot),
      pos + RotateVec2({-half.x, half.y}, rot),
      pos + RotateVec2({-half.x, -half.y}, rot),
      pos + RotateVec2({half.x, -half.y}, rot),
   };
}

} // namespace looper
