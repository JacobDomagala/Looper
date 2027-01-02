#pragma once

#include "fog_of_war.hpp"

#include <nlohmann/json.hpp>

namespace looper::renderer {

[[nodiscard]] inline FogOfWarSettings
ReadFogOfWarSettings(const nlohmann::json& json, const FogOfWarSettings& defaults = {})
{
   if (!json.is_object())
   {
      return SanitizeFogOfWar(defaults);
   }

   FogOfWarSettings settings = defaults;
   if (const auto it = json.find("enabled"); it != json.end() && it->is_boolean())
   {
      settings.enabled = it->get< bool >();
   }
   if (const auto it = json.find("explore_memory"); it != json.end() && it->is_boolean())
   {
      settings.exploreMemory = it->get< bool >();
   }
   if (const auto it = json.find("hide_enemies_outside_fov");
       it != json.end() && it->is_boolean())
   {
      settings.hideEnemiesOutsideFov = it->get< bool >();
   }
   if (const auto it = json.find("view_distance"); it != json.end() && it->is_number())
   {
      settings.viewDistance = it->get< float >();
   }
   if (const auto it = json.find("explored_brightness"); it != json.end() && it->is_number())
   {
      settings.exploredBrightness = it->get< float >();
   }
   if (const auto it = json.find("explored_desaturation"); it != json.end() && it->is_number())
   {
      settings.exploredDesaturation = it->get< float >();
   }
   if (const auto it = json.find("wall_reveal_depth"); it != json.end() && it->is_number())
   {
      settings.wallRevealDepth = it->get< float >();
   }
   if (const auto it = json.find("wall_opacity_threshold"); it != json.end() && it->is_number())
   {
      settings.wallOpacityThreshold = it->get< float >();
   }
   if (const auto it = json.find("shadow_softness"); it != json.end() && it->is_number())
   {
      settings.shadowSoftness = it->get< float >();
   }
   return SanitizeFogOfWar(settings);
}

[[nodiscard]] inline nlohmann::json
WriteFogOfWarSettings(const FogOfWarSettings& rawSettings)
{
   const auto settings = SanitizeFogOfWar(rawSettings);
   return {
      {"enabled", settings.enabled},
      {"explore_memory", settings.exploreMemory},
      {"hide_enemies_outside_fov", settings.hideEnemiesOutsideFov},
      {"view_distance", settings.viewDistance},
      {"explored_brightness", settings.exploredBrightness},
      {"explored_desaturation", settings.exploredDesaturation},
      {"wall_reveal_depth", settings.wallRevealDepth},
      {"wall_opacity_threshold", settings.wallOpacityThreshold},
      {"shadow_softness", settings.shadowSoftness},
   };
}

} // namespace looper::renderer
