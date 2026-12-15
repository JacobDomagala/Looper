#pragma once

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace looper::renderer {

// Opt in per level so existing levels retain their original appearance.
struct LightingSettings
{
   bool enabled = false;
   float ambient = 0.15f;
   float intensity = 1.0f;
   // Extra camera width/height captured on each side, independent of zoom.
   float offscreenMargin = 0.5f;
   // Optional single-frame-feedback diffuse bounce strength (0 disables bounce GI).
   float bounce = 0.0f;
};

// Plain sprites (gizmos, pathfinder nodes, etc.) are unlit by default.
struct LightingMaterial
{
   glm::vec3 emissionColor = glm::vec3(1.0f);
   float emissionStrength = 0.0f;
   float opacity = 0.0f;
   bool receivesLight = false;
};

inline float
FiniteClamp(float value, float minimum, float maximum, float fallback)
{
   return std::isfinite(value) ? std::clamp(value, minimum, maximum) : fallback;
}

inline LightingSettings
SanitizeLighting(LightingSettings settings)
{
   settings.ambient = FiniteClamp(settings.ambient, 0.0f, 1.0f, 0.15f);
   settings.intensity = FiniteClamp(settings.intensity, 0.0f, 10.0f, 1.0f);
   settings.offscreenMargin = FiniteClamp(settings.offscreenMargin, 0.0f, 2.0f, 0.5f);
   settings.bounce = FiniteClamp(settings.bounce, 0.0f, 0.9f, 0.0f);
   return settings;
}

inline float
GetLightingCoverageScale(const LightingSettings& settings)
{
   return 1.0f + 2.0f * SanitizeLighting(settings).offscreenMargin;
}

inline LightingMaterial
SanitizeLighting(LightingMaterial material)
{
   for (int component = 0; component < 3; ++component)
   {
      material.emissionColor[component] =
         FiniteClamp(material.emissionColor[component], 0.0f, 1.0f, 1.0f);
   }
   material.emissionStrength = FiniteClamp(material.emissionStrength, 0.0f, 100.0f, 0.0f);
   material.opacity = FiniteClamp(material.opacity, 0.0f, 1.0f, 0.0f);
   return material;
}

struct CascadeLayout
{
   uint32_t width = 1;
   uint32_t height = 1;
   uint32_t count = 1;
   uint32_t atlasWidth = 2;
   uint32_t atlasHeight = 2;
};

constexpr uint32_t MAX_LIGHTING_EXTENT = 1280u;
// Exceeds the max cascade-0-to-1 probe offset (0.75 * sqrt(2) * 4 = 4.243) so
// every Bilinear Fix segment from cascade c to cascade c+1 is strictly forward.
constexpr float CASCADE_BASE_INTERVAL = 4.5f;

// Up to 2/3 viewport resolution, capped at 1280 pixels on the longest axis. Every
// cascade doubles probe spacing and quadruples both ray count and interval length.
inline CascadeLayout
GetCascadeLayout(uint32_t viewportWidth, uint32_t viewportHeight)
{
   const auto longest = std::max({viewportWidth, viewportHeight, 1u});
   const double scale =
      std::min(2.0 / 3.0, static_cast< double >(MAX_LIGHTING_EXTENT) / static_cast< double >(longest));
   CascadeLayout layout;
   layout.width = std::clamp(
      static_cast< uint32_t >(std::ceil(static_cast< double >(viewportWidth) * scale)), 1u,
      MAX_LIGHTING_EXTENT);
   layout.height = std::clamp(
      static_cast< uint32_t >(std::ceil(static_cast< double >(viewportHeight) * scale)), 1u,
      MAX_LIGHTING_EXTENT);
   const float diagonal =
      std::hypot(static_cast< float >(layout.width), static_cast< float >(layout.height));
   float range = CASCADE_BASE_INTERVAL;
   while (range < diagonal && layout.count < 6u)
   {
      range = range * 4.0f + CASCADE_BASE_INTERVAL;
      ++layout.count;
   }
   for (uint32_t cascade = 0; cascade < layout.count; ++cascade)
   {
      const uint32_t spacing = 2u << cascade;
      layout.atlasWidth =
         std::max(layout.atlasWidth, ((layout.width + spacing - 1u) / spacing + 2u) * spacing);
      layout.atlasHeight =
         std::max(layout.atlasHeight, ((layout.height + spacing - 1u) / spacing + 2u) * spacing);
   }
   return layout;
}

struct LightingCapture
{
   glm::vec2 uvOffset = {};
   glm::ivec2 gridOrigin = {};
};

inline LightingCapture
GetLightingCapture(const glm::mat4& viewProjection, const CascadeLayout& layout,
                   const LightingSettings& settings)
{
   // Keep static geometry on the same texel grid while translating the camera.
   // The integer origin also anchors every cascade's probes to that world grid.
   const auto origin = viewProjection[3];
   if (std::abs(origin.w) < 0.000001f)
   {
      return {};
   }
   const glm::vec2 extent(layout.width, layout.height);
   const auto pixel =
      (glm::vec2(origin) / (origin.w * GetLightingCoverageScale(settings)) * 0.5f + 0.5f) * extent;
   const auto snapped = glm::round(pixel);
   return {(snapped - pixel) / extent, -glm::ivec2(snapped)};
}

} // namespace looper::renderer
