#pragma once

#include "lighting.hpp"
#include <nlohmann/json.hpp>
#include <string>

namespace looper::renderer {

inline float
ReadLightingNumber(const nlohmann::json& json, const char* key, float fallback)
{
   const auto entry = json.find(key);
   return entry != json.end() && entry->is_number() ? entry->get< float >() : fallback;
}

inline bool
ReadLightingBool(const nlohmann::json& json, const char* key, bool fallback)
{
   const auto entry = json.find(key);
   return entry != json.end() && entry->is_boolean() ? entry->get< bool >() : fallback;
}

inline std::string
ReadLightingString(const nlohmann::json& json, const char* key, const std::string& fallback = {})
{
   const auto entry = json.find(key);
   return entry != json.end() && entry->is_string() ? entry->get< std::string >() : fallback;
}

inline LightingSettings
ReadLightingSettings(const nlohmann::json& json)
{
   LightingSettings settings;
   settings.enabled = ReadLightingBool(json, "enabled", settings.enabled);
   settings.ambient = ReadLightingNumber(json, "ambient", settings.ambient);
   settings.intensity = ReadLightingNumber(json, "intensity", settings.intensity);
   settings.offscreenMargin =
      ReadLightingNumber(json, "offscreen_margin", settings.offscreenMargin);
   settings.bounce = ReadLightingNumber(json, "bounce", settings.bounce);
   return SanitizeLighting(settings);
}

inline nlohmann::json
WriteLightingSettings(const LightingSettings& settings)
{
   return {{"enabled", settings.enabled},
           {"ambient", settings.ambient},
           {"intensity", settings.intensity},
           {"offscreen_margin", settings.offscreenMargin},
           {"bounce", settings.bounce}};
}

inline LightingMaterial
ReadLightingMaterial(const nlohmann::json& json, LightingMaterial material = {})
{
   const auto color = json.find("emission_color");
   if (color != json.end() && color->is_array() && color->size() == 3)
   {
      for (int i = 0; i < 3; ++i)
      {
         const auto& component = color->at(static_cast< size_t >(i));
         if (component.is_number())
         {
            material.emissionColor[i] = component.get< float >();
         }
      }
   }
   material.emissionStrength =
      ReadLightingNumber(json, "emission_strength", material.emissionStrength);
   material.opacity = ReadLightingNumber(json, "opacity", material.opacity);
   material.receivesLight = ReadLightingBool(json, "receives_light", material.receivesLight);
   material.hideSprite = ReadLightingBool(json, "hide_sprite", material.hideSprite);

   if (const auto modeStr = ReadLightingString(json, "emitter_mode"); !modeStr.empty())
   {
      material.emitterMode = LightEmitterModeFromString(modeStr);
   }
   material.onDuration = ReadLightingNumber(json, "on_duration", material.onDuration);
   material.offDuration = ReadLightingNumber(json, "off_duration", material.offDuration);
   material.fadeDuration = ReadLightingNumber(json, "fade_duration", material.fadeDuration);
   material.phaseOffset = ReadLightingNumber(json, "phase_offset", material.phaseOffset);
   material.minIntensity = ReadLightingNumber(json, "min_intensity", material.minIntensity);
   material.pulseSpeed = ReadLightingNumber(json, "pulse_speed", material.pulseSpeed);

   material.coneAngle = ReadLightingNumber(json, "cone_angle", material.coneAngle);
   material.coneSoftness = ReadLightingNumber(json, "cone_softness", material.coneSoftness);
   material.coneDirection = ReadLightingNumber(json, "cone_direction", material.coneDirection);

   if (const auto rotModeStr = ReadLightingString(json, "rotation_mode"); !rotModeStr.empty())
   {
      material.rotationMode = LightRotationModeFromString(rotModeStr);
   }
   material.rotationSpeed = ReadLightingNumber(json, "rotation_speed", material.rotationSpeed);
   material.sweepAngle = ReadLightingNumber(json, "sweep_angle", material.sweepAngle);
   material.lightElevation = ReadLightingNumber(json, "light_elevation", material.lightElevation);
   material.lightRadius = ReadLightingNumber(json, "light_radius", material.lightRadius);
   material.ignoreHostOccluder =
      ReadLightingBool(json, "ignore_host_occluder", material.ignoreHostOccluder);

   return SanitizeLighting(material);
}

inline nlohmann::json
WriteLightingMaterial(const LightingMaterial& rawMaterial)
{
   const auto material = SanitizeLighting(rawMaterial);
   nlohmann::json result = {
      {"emission_color",
       {material.emissionColor.x, material.emissionColor.y, material.emissionColor.z}},
      {"emission_strength", material.emissionStrength},
      {"opacity", material.opacity},
      {"receives_light", material.receivesLight},
   };

   if (material.hideSprite)
   {
      result.emplace("hide_sprite", true);
   }

   if (material.emitterMode != LightEmitterMode::Static)
   {
      result.emplace("emitter_mode", std::string(LightEmitterModeToString(material.emitterMode)));
      result.emplace("on_duration", material.onDuration);
      result.emplace("off_duration", material.offDuration);
      result.emplace("fade_duration", material.fadeDuration);
      result.emplace("phase_offset", material.phaseOffset);
      result.emplace("min_intensity", material.minIntensity);
      result.emplace("pulse_speed", material.pulseSpeed);
   }

   if (HasCone(material) || material.coneDirection != 0.0f
       || material.rotationMode != LightRotationMode::None)
   {
      result.emplace("cone_angle", material.coneAngle);
      result.emplace("cone_softness", material.coneSoftness);
      result.emplace("cone_direction", material.coneDirection);
   }

   if (material.rotationMode != LightRotationMode::None)
   {
      result.emplace("rotation_mode",
                     std::string(LightRotationModeToString(material.rotationMode)));
      result.emplace("rotation_speed", material.rotationSpeed);
      result.emplace("sweep_angle", material.sweepAngle);
      if (!result.contains("phase_offset") && material.phaseOffset != 0.0f)
      {
         result.emplace("phase_offset", material.phaseOffset);
      }
   }

   if (material.ignoreHostOccluder || material.lightElevation > 0.001f)
   {
      result.emplace("light_elevation", material.lightElevation);
      result.emplace("light_radius", material.lightRadius);
      if (material.ignoreHostOccluder)
      {
         result.emplace("ignore_host_occluder", true);
      }
   }

   return result;
}

} // namespace looper::renderer
