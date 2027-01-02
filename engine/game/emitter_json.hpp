#pragma once

#include "emitter.hpp"
#include "renderer/lighting_json.hpp"

#include <nlohmann/json.hpp>
#include <string>

namespace looper {

inline EmitterRegion
ReadEmitterRegion(const nlohmann::json& json)
{
   EmitterRegion region;
   if (!json.is_object())
   {
      return SanitizeEmitterRegion(region);
   }

   if (const auto shapeStr = renderer::ReadLightingString(json, "shape"); !shapeStr.empty())
   {
      region.shape = EmitterRegionShapeFromString(shapeStr);
   }
   region.radius = renderer::ReadLightingNumber(json, "radius", region.radius);
   if (const auto extIt = json.find("half_extents");
       extIt != json.end() && extIt->is_array() && extIt->size() == 2)
   {
      if (extIt->at(0).is_number())
      {
         region.halfExtents.x = extIt->at(0).get< float >();
      }
      if (extIt->at(1).is_number())
      {
         region.halfExtents.y = extIt->at(1).get< float >();
      }
   }
   region.falloff = renderer::ReadLightingNumber(json, "falloff", region.falloff);
   return SanitizeEmitterRegion(region);
}

inline nlohmann::json
WriteEmitterRegion(const EmitterRegion& rawRegion)
{
   const auto region = SanitizeEmitterRegion(rawRegion);
   nlohmann::json result = {
      {"shape", std::string(EmitterRegionShapeToString(region.shape))},
   };
   if (region.shape == EmitterRegionShape::Circle)
   {
      result.emplace("radius", region.radius);
      result.emplace("falloff", region.falloff);
   }
   else if (region.shape == EmitterRegionShape::Rectangle)
   {
      result.emplace("half_extents", nlohmann::json{region.halfExtents.x, region.halfExtents.y});
      result.emplace("falloff", region.falloff);
   }
   return result;
}

inline LightEmitterParams
ReadLightEmitterParams(const nlohmann::json& json, LightEmitterParams params = {})
{
   if (!json.is_object())
   {
      return SanitizeLightEmitterParams(params);
   }

   const auto colorIt = json.find("color");
   if (colorIt != json.end() && colorIt->is_array() && colorIt->size() == 3)
   {
      if (colorIt->at(0).is_number())
      {
         params.color.x = colorIt->at(0).get< float >();
      }
      if (colorIt->at(1).is_number())
      {
         params.color.y = colorIt->at(1).get< float >();
      }
      if (colorIt->at(2).is_number())
      {
         params.color.z = colorIt->at(2).get< float >();
      }
   }

   params.strength = renderer::ReadLightingNumber(json, "strength", params.strength);
   if (const auto modeStr = renderer::ReadLightingString(json, "emitter_mode"); !modeStr.empty())
   {
      params.emitterMode = renderer::LightEmitterModeFromString(modeStr);
   }
   params.onDuration = renderer::ReadLightingNumber(json, "on_duration", params.onDuration);
   params.offDuration = renderer::ReadLightingNumber(json, "off_duration", params.offDuration);
   params.fadeDuration = renderer::ReadLightingNumber(json, "fade_duration", params.fadeDuration);
   params.phaseOffset = renderer::ReadLightingNumber(json, "phase_offset", params.phaseOffset);
   params.minIntensity = renderer::ReadLightingNumber(json, "min_intensity", params.minIntensity);
   params.pulseSpeed = renderer::ReadLightingNumber(json, "pulse_speed", params.pulseSpeed);

   params.coneAngle = renderer::ReadLightingNumber(json, "cone_angle", params.coneAngle);
   params.coneSoftness = renderer::ReadLightingNumber(json, "cone_softness", params.coneSoftness);

   if (const auto rotStr = renderer::ReadLightingString(json, "rotation_mode"); !rotStr.empty())
   {
      params.rotationMode = renderer::LightRotationModeFromString(rotStr);
   }
   params.rotationSpeed =
      renderer::ReadLightingNumber(json, "rotation_speed", params.rotationSpeed);
   params.sweepAngle = renderer::ReadLightingNumber(json, "sweep_angle", params.sweepAngle);

   params.lightElevation =
      renderer::ReadLightingNumber(json, "light_elevation", params.lightElevation);
   params.lightRadius = renderer::ReadLightingNumber(json, "light_radius", params.lightRadius);
   params.ignoreHostOccluder =
      renderer::ReadLightingBool(json, "ignore_host_occluder", params.ignoreHostOccluder);

   return SanitizeLightEmitterParams(params);
}

inline nlohmann::json
WriteLightEmitterParams(const LightEmitterParams& rawParams)
{
   const auto params = SanitizeLightEmitterParams(rawParams);
   nlohmann::json result = {
      {"color", {params.color.x, params.color.y, params.color.z}},
      {"strength", params.strength},
   };

   if (params.emitterMode != renderer::LightEmitterMode::Static)
   {
      result.emplace("emitter_mode",
                     std::string(renderer::LightEmitterModeToString(params.emitterMode)));
      result.emplace("on_duration", params.onDuration);
      result.emplace("off_duration", params.offDuration);
      result.emplace("fade_duration", params.fadeDuration);
      result.emplace("phase_offset", params.phaseOffset);
      result.emplace("min_intensity", params.minIntensity);
      result.emplace("pulse_speed", params.pulseSpeed);
   }

   if (params.HasCone() || params.rotationMode != renderer::LightRotationMode::None)
   {
      result.emplace("cone_angle", params.coneAngle);
      result.emplace("cone_softness", params.coneSoftness);
   }

   if (params.rotationMode != renderer::LightRotationMode::None)
   {
      result.emplace("rotation_mode",
                     std::string(renderer::LightRotationModeToString(params.rotationMode)));
      result.emplace("rotation_speed", params.rotationSpeed);
      result.emplace("sweep_angle", params.sweepAngle);
      if (!result.contains("phase_offset") && params.phaseOffset != 0.0f)
      {
         result.emplace("phase_offset", params.phaseOffset);
      }
   }

   if (params.ignoreHostOccluder || params.lightElevation > 0.001f)
   {
      result.emplace("light_elevation", params.lightElevation);
      result.emplace("light_radius", params.lightRadius);
      if (params.ignoreHostOccluder)
      {
         result.emplace("ignore_host_occluder", true);
      }
   }

   return result;
}

inline SoundEmitterParams
ReadSoundEmitterParams(const nlohmann::json& json, SoundEmitterParams params = {})
{
   if (!json.is_object())
   {
      return SanitizeSoundEmitterParams(params);
   }

   params.clipPath = renderer::ReadLightingString(json, "clip", params.clipPath);
   if (const auto busStr = renderer::ReadLightingString(json, "bus"); !busStr.empty())
   {
      params.bus = audio::AudioBusFromString(busStr);
   }
   if (const auto trigStr = renderer::ReadLightingString(json, "trigger"); !trigStr.empty())
   {
      params.trigger = SoundTriggerFromString(trigStr);
   }
   params.loop = renderer::ReadLightingBool(json, "loop", params.loop);
   params.spatial = renderer::ReadLightingBool(json, "spatial", params.spatial);
   params.autoPlay = renderer::ReadLightingBool(json, "auto_play", params.autoPlay);
   params.volume = renderer::ReadLightingNumber(json, "volume", params.volume);
   params.pitch = renderer::ReadLightingNumber(json, "pitch", params.pitch);
   params.pitchJitter = renderer::ReadLightingNumber(json, "pitch_jitter", params.pitchJitter);
   params.minDistance = renderer::ReadLightingNumber(json, "min_distance", params.minDistance);
   params.maxDistance = renderer::ReadLightingNumber(json, "max_distance", params.maxDistance);
   params.rolloff = renderer::ReadLightingNumber(json, "rolloff", params.rolloff);
   params.fadeTime = renderer::ReadLightingNumber(json, "fade_time", params.fadeTime);
   return SanitizeSoundEmitterParams(params);
}

inline nlohmann::json
WriteSoundEmitterParams(const SoundEmitterParams& rawParams)
{
   const auto params = SanitizeSoundEmitterParams(rawParams);
   nlohmann::json result = {
      {"clip", params.clipPath},
      {"bus", std::string(audio::AudioBusToString(params.bus))},
      {"trigger", std::string(SoundTriggerToString(params.trigger))},
      {"loop", params.loop},
      {"spatial", params.spatial},
      {"auto_play", params.autoPlay},
      {"volume", params.volume},
      {"pitch", params.pitch},
      {"fade_time", params.fadeTime},
   };

   if (params.pitchJitter > 1e-4f)
   {
      result.emplace("pitch_jitter", params.pitchJitter);
   }
   if (params.spatial)
   {
      result.emplace("min_distance", params.minDistance);
      result.emplace("max_distance", params.maxDistance);
      result.emplace("rolloff", params.rolloff);
   }
   return result;
}

inline EmitterSpec
ReadEmitterSpec(const nlohmann::json& json, EmitterSpec spec = MakeDefaultAttachedLightSpec())
{
   if (!json.is_object())
   {
      return SanitizeEmitterSpec(spec);
   }

   if (const auto nameStr = renderer::ReadLightingString(json, "name"); !nameStr.empty())
   {
      spec.name = nameStr;
   }
   if (const auto kindStr = renderer::ReadLightingString(json, "kind"); !kindStr.empty())
   {
      spec.kind = EmitterKindFromString(kindStr);
   }
   spec.enabled = renderer::ReadLightingBool(json, "enabled", spec.enabled);

   if (const auto offIt = json.find("local_offset");
       offIt != json.end() && offIt->is_array() && offIt->size() == 2)
   {
      if (offIt->at(0).is_number())
      {
         spec.localOffset.x = offIt->at(0).get< float >();
      }
      if (offIt->at(1).is_number())
      {
         spec.localOffset.y = offIt->at(1).get< float >();
      }
   }
   spec.localRotationDeg =
      renderer::ReadLightingNumber(json, "local_rotation", spec.localRotationDeg);

   if (const auto sizeIt = json.find("size");
       sizeIt != json.end() && sizeIt->is_array() && sizeIt->size() == 2)
   {
      if (sizeIt->at(0).is_number())
      {
         spec.size.x = sizeIt->at(0).get< float >();
      }
      if (sizeIt->at(1).is_number())
      {
         spec.size.y = sizeIt->at(1).get< float >();
      }
   }

   if (const auto regionIt = json.find("region"); regionIt != json.end() && regionIt->is_object())
   {
      spec.region = ReadEmitterRegion(*regionIt);
   }
   if (const auto lightIt = json.find("light"); lightIt != json.end() && lightIt->is_object())
   {
      spec.light = ReadLightEmitterParams(*lightIt, spec.light);
   }
   if (const auto soundIt = json.find("sound"); soundIt != json.end() && soundIt->is_object())
   {
      spec.sound = ReadSoundEmitterParams(*soundIt, spec.sound);
   }

   return SanitizeEmitterSpec(spec);
}

inline nlohmann::json
WriteEmitterSpec(const EmitterSpec& rawSpec, bool includeLocalTransform)
{
   const auto spec = SanitizeEmitterSpec(rawSpec);
   nlohmann::json result = {
      {"name", spec.name},
      {"kind", std::string(EmitterKindToString(spec.kind))},
      {"enabled", spec.enabled},
      {"size", {spec.size.x, spec.size.y}},
   };

   if (includeLocalTransform)
   {
      result.emplace("local_offset", nlohmann::json{spec.localOffset.x, spec.localOffset.y});
      result.emplace("local_rotation", spec.localRotationDeg);
   }

   if (spec.region.IsRegional())
   {
      result.emplace("region", WriteEmitterRegion(spec.region));
   }

   if (spec.kind == EmitterKind::Light)
   {
      result.emplace("light", WriteLightEmitterParams(spec.light));
   }
   else if (spec.kind == EmitterKind::Sound)
   {
      result.emplace("sound", WriteSoundEmitterParams(spec.sound));
   }

   return result;
}

inline nlohmann::json
WriteStandaloneEmitter(const Emitter& emitter)
{
   nlohmann::json result = WriteEmitterSpec(emitter.GetSpec(), false);
   result.emplace("position", nlohmann::json{emitter.GetPosition().x, emitter.GetPosition().y});
   result.emplace("rotation", emitter.GetRotation());
   result.emplace("editor_group", emitter.editorGroup_);
   return result;
}

struct StandaloneEmitterData
{
   glm::vec2 position = {};
   float rotationRad = 0.0f;
   std::string editorGroup = "Default";
   EmitterSpec spec = MakeDefaultStandaloneLightSpec();
};

inline StandaloneEmitterData
ReadStandaloneEmitterData(const nlohmann::json& json)
{
   StandaloneEmitterData data;
   if (!json.is_object())
   {
      return data;
   }

   if (const auto posIt = json.find("position");
       posIt != json.end() && posIt->is_array() && posIt->size() == 2)
   {
      if (posIt->at(0).is_number())
      {
         data.position.x = posIt->at(0).get< float >();
      }
      if (posIt->at(1).is_number())
      {
         data.position.y = posIt->at(1).get< float >();
      }
   }
   data.rotationRad = renderer::ReadLightingNumber(json, "rotation", 0.0f);
   if (const auto groupStr = renderer::ReadLightingString(json, "editor_group"); !groupStr.empty())
   {
      data.editorGroup = groupStr;
   }
   const auto kind = EmitterKindFromString(renderer::ReadLightingString(json, "kind"));
   const auto defaultSpec = (kind == EmitterKind::Sound) ? MakeDefaultStandaloneSoundSpec()
                                                         : MakeDefaultStandaloneLightSpec();
   data.spec = ReadEmitterSpec(json, defaultSpec);
   return data;
}

} // namespace looper
