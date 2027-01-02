#pragma once

#include "lighting.hpp"

#include <glm/glm.hpp>

#include <cmath>
#include <cstdint>

namespace looper::renderer {

struct FogOfWarSettings
{
   // Optional max sight range in world units (0 = unlimited across the viewport).
   float viewDistance = 0.0f;
   // Brightness of previously explored static geometry outside current LOS [0..1].
   float exploredBrightness = 0.32f;
   // Cool desaturation applied to previously explored static geometry [0..1].
   float exploredDesaturation = 0.72f;
   // How deep into the front face of a blocking wall/building remains visible (world units).
   float wallRevealDepth = 40.0f;
   // Anti-aliased shadow penumbra softness [0..1].
   float shadowSoftness = 0.35f;
   bool enabled = true;
   bool exploreMemory = true;
   bool hideEnemiesOutsideFov = true;
};

struct FogOfWarState
{
   glm::vec2 viewerPos = {};
   // World-space rectangle mapped onto the persistent exploration texture: {originX, originY, width, height}.
   glm::vec4 worldBounds = {0.0f, 0.0f, 16384.0f, 16384.0f};
   int32_t playerRenderIdx = -1;
   FogOfWarSettings settings = {};
   bool active = false;
};

[[nodiscard]] inline FogOfWarSettings
SanitizeFogOfWar(FogOfWarSettings settings)
{
   settings.viewDistance = FiniteClamp(settings.viewDistance, 0.0f, 8000.0f, 0.0f);
   settings.exploredBrightness = FiniteClamp(settings.exploredBrightness, 0.0f, 1.0f, 0.32f);
   settings.exploredDesaturation = FiniteClamp(settings.exploredDesaturation, 0.0f, 1.0f, 0.72f);
   settings.wallRevealDepth = FiniteClamp(settings.wallRevealDepth, 0.0f, 200.0f, 40.0f);
   settings.shadowSoftness = FiniteClamp(settings.shadowSoftness, 0.0f, 1.0f, 0.35f);
   return settings;
}

[[nodiscard]] inline bool
FogOfWarSettingsEqual(const FogOfWarSettings& a, const FogOfWarSettings& b, float eps = 1e-5f)
{
   const auto isNear = [eps](float x, float y) { return std::abs(x - y) <= eps; };
   return a.enabled == b.enabled && a.exploreMemory == b.exploreMemory
          && a.hideEnemiesOutsideFov == b.hideEnemiesOutsideFov
          && isNear(a.viewDistance, b.viewDistance)
          && isNear(a.exploredBrightness, b.exploredBrightness)
          && isNear(a.exploredDesaturation, b.exploredDesaturation)
          && isNear(a.wallRevealDepth, b.wallRevealDepth)
          && isNear(a.shadowSoftness, b.shadowSoftness);
}

[[nodiscard]] inline bool
IsPointWithinFogRange(const glm::vec2& viewerPos, const glm::vec2& targetPos,
                      const FogOfWarSettings& rawSettings)
{
   const auto settings = SanitizeFogOfWar(rawSettings);
   if (settings.viewDistance <= 1.0f)
   {
      return true;
   }
   return glm::length(targetPos - viewerPos) <= settings.viewDistance;
}

} // namespace looper::renderer
