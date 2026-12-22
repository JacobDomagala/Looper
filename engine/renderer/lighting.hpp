#pragma once

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string_view>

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

enum class LightEmitterMode : std::uint8_t
{
   Static,
   Blink,
   Pulse,
   Flicker
};

enum class LightRotationMode : std::uint8_t
{
   None,
   Spin,
   Sweep
};

[[nodiscard]] inline std::string_view
LightEmitterModeToString(LightEmitterMode mode)
{
   switch (mode)
   {
      case LightEmitterMode::Blink:
         return "Blink";
      case LightEmitterMode::Pulse:
         return "Pulse";
      case LightEmitterMode::Flicker:
         return "Flicker";
      case LightEmitterMode::Static:
      default:
         return "Static";
   }
}

[[nodiscard]] inline LightEmitterMode
LightEmitterModeFromString(std::string_view value)
{
   if (value == "Blink" || value == "blink")
   {
      return LightEmitterMode::Blink;
   }
   if (value == "Pulse" || value == "pulse")
   {
      return LightEmitterMode::Pulse;
   }
   if (value == "Flicker" || value == "flicker")
   {
      return LightEmitterMode::Flicker;
   }
   return LightEmitterMode::Static;
}

[[nodiscard]] inline std::string_view
LightRotationModeToString(LightRotationMode mode)
{
   switch (mode)
   {
      case LightRotationMode::Spin:
         return "Spin";
      case LightRotationMode::Sweep:
         return "Sweep";
      case LightRotationMode::None:
      default:
         return "None";
   }
}

[[nodiscard]] inline LightRotationMode
LightRotationModeFromString(std::string_view value)
{
   if (value == "Spin" || value == "spin")
   {
      return LightRotationMode::Spin;
   }
   if (value == "Sweep" || value == "sweep")
   {
      return LightRotationMode::Sweep;
   }
   return LightRotationMode::None;
}

// Plain sprites (gizmos, pathfinder nodes, etc.) are unlit by default.
struct LightingMaterial
{
   glm::vec3 emissionColor = glm::vec3(1.0f);
   float emissionStrength = 0.0f;
   float opacity = 0.0f;
   bool receivesLight = false;
   bool hideSprite = false;

   // Time-based emitter modulation
   LightEmitterMode emitterMode = LightEmitterMode::Static;
   float onDuration = 2.0f;
   float offDuration = 1.0f;
   float fadeDuration = 0.0f;
   float phaseOffset = 0.0f;
   float minIntensity = 0.0f;
   float pulseSpeed = 1.0f;

   // Directional cone light (360 degrees = omnidirectional)
   float coneAngle = 360.0f;
   float coneSoftness = 0.25f;
   float coneDirection = 0.0f; // local direction offset in degrees relative to sprite rotation

   // Dynamic cone rotation
   LightRotationMode rotationMode = LightRotationMode::None;
   float rotationSpeed = 45.0f; // deg/sec (Spin and Sweep peak angular speed)
   float sweepAngle = 45.0f;    // +/- degrees around coneDirection (Sweep)

   // Elevated / mounted direct light options (bypasses RC self-occlusion when active)
   float lightElevation = 0.0f;     // 0 = standard ground RC; >0 skips occluders shorter than this
   float lightRadius = 350.0f;      // direct light reach in world units
   bool ignoreHostOccluder = false; // skips contiguous occluder the light starts inside (e.g. car roof)
};

struct DirectLightSource
{
   glm::vec2 worldPos = {};
   float worldRadius = 350.0f;
   float elevation = 0.0f;
   glm::vec3 color = {};
   bool ignoreHostOccluder = false;
   glm::vec2 worldConeDir = {1.0f, 0.0f};
   float cosOuter = -2.0f; // < -1.5 => omnidirectional
   float cosInner = -2.0f;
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
   return 1.0f + (2.0f * SanitizeLighting(settings).offscreenMargin);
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
   material.onDuration = FiniteClamp(material.onDuration, 0.0f, 3600.0f, 2.0f);
   material.offDuration = FiniteClamp(material.offDuration, 0.0f, 3600.0f, 1.0f);
   material.fadeDuration = FiniteClamp(material.fadeDuration, 0.0f, 60.0f, 0.0f);
   material.phaseOffset = FiniteClamp(material.phaseOffset, -3600.0f, 3600.0f, 0.0f);
   material.minIntensity = FiniteClamp(material.minIntensity, 0.0f, 1.0f, 0.0f);
   material.pulseSpeed = FiniteClamp(material.pulseSpeed, 0.05f, 20.0f, 1.0f);
   material.coneAngle = FiniteClamp(material.coneAngle, 1.0f, 360.0f, 360.0f);
   material.coneSoftness = FiniteClamp(material.coneSoftness, 0.0f, 1.0f, 0.25f);
   material.coneDirection = FiniteClamp(material.coneDirection, -360.0f, 360.0f, 0.0f);
   material.rotationSpeed = FiniteClamp(material.rotationSpeed, -720.0f, 720.0f, 45.0f);
   material.sweepAngle = FiniteClamp(material.sweepAngle, 1.0f, 180.0f, 45.0f);
   material.lightElevation = FiniteClamp(material.lightElevation, 0.0f, 1.0f, 0.0f);
   material.lightRadius = FiniteClamp(material.lightRadius, 10.0f, 8000.0f, 350.0f);
   return material;
}

[[nodiscard]] inline bool
HasCone(const LightingMaterial& material)
{
   return std::isfinite(material.coneAngle) && material.coneAngle < 359.5f;
}

[[nodiscard]] inline bool
UsesDirectLightPass(const LightingMaterial& material)
{
   if (!std::isfinite(material.emissionStrength) || material.emissionStrength <= 0.0f)
   {
      return false;
   }
   return material.ignoreHostOccluder
          || (std::isfinite(material.lightElevation) && material.lightElevation > 0.001f);
}

[[nodiscard]] inline bool
HasDynamicLight(const LightingMaterial& material)
{
   if (!std::isfinite(material.emissionStrength) || material.emissionStrength <= 0.0f)
   {
      return false;
   }
   return material.emitterMode != LightEmitterMode::Static
          || (HasCone(material) && material.rotationMode != LightRotationMode::None);
}

[[nodiscard]] inline float
EvaluateEmitterIntensity(const LightingMaterial& rawMaterial, float timeSeconds)
{
   const auto material = SanitizeLighting(rawMaterial);
   const float safeTime = std::isfinite(timeSeconds) ? timeSeconds : 0.0f;
   const float t = safeTime + material.phaseOffset;

   auto const smooth01 = [](float x) {
      const float clamped = std::clamp(x, 0.0f, 1.0f);
      return clamped * clamped * (3.0f - (2.0f * clamped));
   };

   switch (material.emitterMode)
   {
      case LightEmitterMode::Static:
         return 1.0f;

      case LightEmitterMode::Blink: {
         const float period = material.onDuration + material.offDuration;
         if (period <= 1e-4f)
         {
            return material.onDuration > 0.0f ? 1.0f : material.minIntensity;
         }
         float phase = std::fmod(t, period);
         if (phase < 0.0f)
         {
            phase += period;
         }

         float factor = 0.0f;
         if (material.fadeDuration <= 1e-4f)
         {
            factor = phase < material.onDuration ? 1.0f : 0.0f;
         }
         else if (phase < material.onDuration)
         {
            const float fadeIn = std::min(material.fadeDuration, material.onDuration * 0.5f);
            factor = fadeIn > 1e-4f ? smooth01(phase / fadeIn) : 1.0f;
         }
         else
         {
            const float fadeOut = std::min(material.fadeDuration, material.offDuration);
            const float offElapsed = phase - material.onDuration;
            factor = fadeOut > 1e-4f ? (1.0f - smooth01(offElapsed / fadeOut)) : 0.0f;
         }
         return std::lerp(material.minIntensity, 1.0f, factor);
      }

      case LightEmitterMode::Pulse: {
         const float wave =
            0.5f + (0.5f * std::cos(t * material.pulseSpeed * 2.0f * std::numbers::pi_v< float >));
         return std::lerp(material.minIntensity, 1.0f, wave);
      }

      case LightEmitterMode::Flicker: {
         const float u = t * material.pulseSpeed;
         const float wave = 0.50f + (0.22f * std::sin(u * 13.7f))
                            + (0.16f * std::sin((u * 29.3f) + 1.1f))
                            + (0.12f * std::sin((u * 53.1f) + 2.7f));
         const float shaped = std::clamp((wave - 0.18f) / 0.68f, 0.0f, 1.0f);
         return std::lerp(material.minIntensity, 1.0f, shaped * shaped);
      }
   }

   return 1.0f;
}

[[nodiscard]] inline float
EvaluateEmitterConeDirectionDeg(const LightingMaterial& rawMaterial, float timeSeconds)
{
   const auto material = SanitizeLighting(rawMaterial);
   const float safeTime = std::isfinite(timeSeconds) ? timeSeconds : 0.0f;
   const float t = safeTime + material.phaseOffset;

   switch (material.rotationMode)
   {
      case LightRotationMode::None:
         return material.coneDirection;

      case LightRotationMode::Spin:
         return material.coneDirection + (t * material.rotationSpeed);

      case LightRotationMode::Sweep: {
         const float angularFreq =
            material.sweepAngle > 1e-3f ? (material.rotationSpeed / material.sweepAngle) : 0.0f;
         return material.coneDirection + (material.sweepAngle * std::sin(t * angularFreq));
      }
   }

   return material.coneDirection;
}

inline void
PackConeParameters(glm::mat4& model, float coneDirRad, float coneHalfAngleRad, float coneSoftness)
{
   model[0][3] = std::isfinite(coneDirRad) ? coneDirRad : 0.0f;
   model[1][3] = (std::isfinite(coneHalfAngleRad) && coneHalfAngleRad > 0.0f
                  && coneHalfAngleRad < std::numbers::pi_v< float >)
                    ? coneHalfAngleRad
                    : 0.0f;
   model[2][3] = FiniteClamp(coneSoftness, 0.0f, 1.0f, 0.25f);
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

// Up to 2/3 viewport resolution, capped at 'maxExtent' pixels on the longest axis. Every
// cascade doubles probe spacing and quadruples both ray count and interval length.
inline CascadeLayout
GetCascadeLayout(uint32_t viewportWidth, uint32_t viewportHeight,
                 uint32_t maxExtent = MAX_LIGHTING_EXTENT)
{
   const auto clampedMax = std::max(maxExtent, 1u);
   const auto longest = std::max({viewportWidth, viewportHeight, 1u});
   const double scale =
      std::min(2.0 / 3.0, static_cast< double >(clampedMax) / static_cast< double >(longest));
   CascadeLayout layout;
   layout.width = std::clamp(
      static_cast< uint32_t >(std::ceil(static_cast< double >(viewportWidth) * scale)), 1u,
      clampedMax);
   layout.height = std::clamp(
      static_cast< uint32_t >(std::ceil(static_cast< double >(viewportHeight) * scale)), 1u,
      clampedMax);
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
   return {.uvOffset = (snapped - pixel) / extent, .gridOrigin = -glm::ivec2(snapped)};
}

} // namespace looper::renderer
