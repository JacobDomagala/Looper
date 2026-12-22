#include "renderer/lighting_json.hpp"
#include "renderer/types.hpp"

#include <glm/gtc/matrix_access.hpp>

#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace looper::renderer;

namespace {
void
Require(bool condition, const char* message)
{
   if (!condition)
   {
      throw std::runtime_error(message);
   }
}
} // namespace

int
main()
try
{
   Require(!ReadLightingSettings({}).enabled, "Legacy levels must retain unlit rendering");
   const LightingSettings settings = {
      .enabled = true,
      .ambient = 0.2f,
      .intensity = 2.0f,
      .offscreenMargin = 0.75f,
      .bounce = 0.45f,
   };
   const auto restored = ReadLightingSettings(WriteLightingSettings(settings));
   Require(restored.enabled && restored.ambient == settings.ambient
              && restored.intensity == settings.intensity
              && restored.offscreenMargin == settings.offscreenMargin
              && restored.bounce == settings.bounce,
           "Settings must round trip");
   Require(ReadLightingSettings({}).offscreenMargin == 0.5f
              && ReadLightingSettings({}).bounce == 0.0f,
           "Levels without optional lighting settings must receive defaults");
   Require(ReadLightingSettings({{"bounce", -1.0f}}).bounce == 0.0f
              && ReadLightingSettings({{"bounce", 5.0f}}).bounce == 0.9f
              && ReadLightingSettings({{"bounce", "invalid"}}).bounce == 0.0f,
           "Bounce GI must be bounded and handle malformed settings");
   auto invalidBounce = settings;
   invalidBounce.bounce = std::numeric_limits< float >::quiet_NaN();
   Require(SanitizeLighting(invalidBounce).bounce == 0.0f,
           "Non-finite bounce values must fall back to zero");
   Require(GetLightingCoverageScale(
              {.enabled = true, .ambient = 0.0f, .intensity = 1.0f, .offscreenMargin = 0.0f})
                 == 1.0f
              && GetLightingCoverageScale({}) == 2.0f && GetLightingCoverageScale(settings) == 2.5f,
           "Coverage must add the margin to both sides of the viewport");
   Require(ReadLightingSettings({{"offscreen_margin", -1.0f}}).offscreenMargin == 0.0f
              && ReadLightingSettings({{"offscreen_margin", 100.0f}}).offscreenMargin == 2.0f
              && ReadLightingSettings({{"offscreen_margin", "invalid"}}).offscreenMargin == 0.5f,
           "Off-screen coverage must be bounded and handle malformed settings");
   auto invalidCoverage = settings;
   invalidCoverage.offscreenMargin = std::numeric_limits< float >::infinity();
   Require(GetLightingCoverageScale(invalidCoverage) == 2.0f,
           "Non-finite off-screen margins must fall back to the default");
   const LightingMaterial material = {
      .emissionColor = {0.2f, 0.5f, 0.9f},
      .emissionStrength = 12.0f,
      .opacity = 0.75f,
      .receivesLight = true,
   };
   const auto restoredMaterial = ReadLightingMaterial(WriteLightingMaterial(material));
   Require(restoredMaterial.emissionColor == material.emissionColor
              && restoredMaterial.emissionStrength == material.emissionStrength
              && restoredMaterial.opacity == material.opacity && restoredMaterial.receivesLight,
           "Materials must round trip");
   const auto legacy = ReadLightingMaterial({}, material);
   Require(legacy.opacity == material.opacity && legacy.receivesLight,
           "Missing material fields must preserve object defaults");
   const auto invalid =
      ReadLightingSettings({{"enabled", "bad"}, {"ambient", -100.0f}, {"intensity", 10000.0f}});
   Require(!invalid.enabled && invalid.ambient == 0.0f && invalid.intensity == 10.0f,
           "Invalid settings must be bounded");
   auto invalidMaterial = material;
   invalidMaterial.emissionStrength = std::numeric_limits< float >::infinity();
   invalidMaterial.opacity = std::numeric_limits< float >::quiet_NaN();
   invalidMaterial = SanitizeLighting(invalidMaterial);
   Require(invalidMaterial.emissionStrength == 0.0f && invalidMaterial.opacity == 0.0f,
           "Non-finite material values must not enter shaders");
   const auto malformed = ReadLightingMaterial(
      {{"emission_color", {1, "invalid", -3}}, {"opacity", "invalid"}}, material);
   Require(malformed.emissionColor.y == material.emissionColor.y
              && malformed.emissionColor.z == 0.0f && malformed.opacity == material.opacity,
           "Malformed optional fields must be handled safely");

   for (const auto extent : {
           glm::uvec2{0, 0},
           glm::uvec2{1, 1},
           glm::uvec2{3, 29},
           glm::uvec2{1919, 1079},
           glm::uvec2{1920, 1080},
           glm::uvec2{7680, 4320},
           glm::uvec2{16384, 1},
        })
   {
      const auto layout = GetCascadeLayout(extent.x, extent.y);
      Require(layout.width > 0 && layout.height > 0 && layout.width <= MAX_LIGHTING_EXTENT
                 && layout.height <= MAX_LIGHTING_EXTENT,
              "Lighting extent must be nonzero and bounded");
      float end = 0.0f;
      float length = CASCADE_BASE_INTERVAL;
      for (uint32_t cascade = 0; cascade < layout.count; ++cascade)
      {
         const auto spacing = 2u << cascade;
         const auto columns = ((layout.width + spacing - 1u) / spacing) + 2u;
         const auto rows = ((layout.height + spacing - 1u) / spacing) + 2u;
         Require(columns * spacing <= layout.atlasWidth && rows * spacing <= layout.atlasHeight,
                 "Every directional tile must fit its atlas, including odd extents");
         end += length;
         length *= 4.0f;
      }
      Require(
         end >= std::hypot(static_cast< float >(layout.width), static_cast< float >(layout.height)),
         "Contiguous cascade intervals must cover the viewport diagonal");
   }
   {
      const auto layout4k = GetCascadeLayout(3840u, 2160u, 2560u);
      Require(layout4k.width == 2560u && layout4k.height == 1440u && layout4k.count == 6u,
              "4K viewport with 2560 max lighting extent must use 2560x1440 and 6 cascades");
      float end = 0.0f;
      float length = CASCADE_BASE_INTERVAL;
      for (uint32_t cascade = 0; cascade < layout4k.count; ++cascade)
      {
         const auto spacing = 2u << cascade;
         const auto columns = ((layout4k.width + spacing - 1u) / spacing) + 2u;
         const auto rows = ((layout4k.height + spacing - 1u) / spacing) + 2u;
         Require(columns * spacing <= layout4k.atlasWidth
                    && rows * spacing <= layout4k.atlasHeight,
                 "4K directional tiles must fit the cascade atlas");
         end += length;
         length *= 4.0f;
      }
      Require(end >= std::hypot(static_cast< float >(layout4k.width),
                                static_cast< float >(layout4k.height)),
              "4K cascade intervals must cover the viewport diagonal");
   }
   Require(PackOptionalTextureIDs(-1, -1) == 0.0f,
           "Missing optional normal and height IDs must pack to zero");
   Require(PackOptionalTextureIDs(0, -1) == 1.0f,
           "Normal-only packing must remain backwards compatible");
   {
      const auto packed = static_cast< uint32_t >(PackOptionalTextureIDs(42, 317));
      Require((packed & 0xFFFU) == 43U && ((packed >> 12U) & 0xFFFU) == 318U,
              "Packed normal and height texture IDs must round-trip exactly through float");
   }

   // Dynamic light emitter modes: Static, Blink (step & fade), Pulse, Flicker
   {
      const auto near = [](float a, float b, float eps = 1e-3f) { return std::abs(a - b) <= eps; };

      LightingMaterial staticMat;
      staticMat.emissionStrength = 5.0f;
      Require(!HasCone(staticMat) && !HasDynamicLight(staticMat),
              "Default emitting material must be static omnidirectional");
      Require(near(EvaluateEmitterIntensity(staticMat, 0.0f), 1.0f)
                 && near(EvaluateEmitterIntensity(staticMat, 12.34f), 1.0f),
              "Static emitter must always evaluate to 1.0");

      LightingMaterial blinkMat;
      blinkMat.emissionStrength = 8.0f;
      blinkMat.emitterMode = LightEmitterMode::Blink;
      blinkMat.onDuration = 2.0f;
      blinkMat.offDuration = 1.0f;
      blinkMat.fadeDuration = 0.0f;
      blinkMat.minIntensity = 0.2f;
      Require(HasDynamicLight(blinkMat), "Blink emitter with emission > 0 must be dynamic");
      Require(near(EvaluateEmitterIntensity(blinkMat, 0.0f), 1.0f)
                 && near(EvaluateEmitterIntensity(blinkMat, 1.9f), 1.0f),
              "Blink emitter must be ON during onDuration");
      Require(near(EvaluateEmitterIntensity(blinkMat, 2.1f), 0.2f)
                 && near(EvaluateEmitterIntensity(blinkMat, 2.9f), 0.2f),
              "Blink emitter must drop to minIntensity during offDuration");
      Require(near(EvaluateEmitterIntensity(blinkMat, 3.5f), 1.0f),
              "Blink emitter must wrap cleanly into next cycle");
      Require(near(EvaluateEmitterIntensity(blinkMat, -0.5f), 0.2f),
              "Negative time must wrap cleanly into off phase");

      // Phase offset shifts the blink window
      blinkMat.phaseOffset = 2.0f;
      Require(near(EvaluateEmitterIntensity(blinkMat, 0.2f), 0.2f),
              "Phase offset of 2s must start in the OFF window");

      // Fade duration produces smooth intermediate brightness at transitions
      blinkMat.phaseOffset = 0.0f;
      blinkMat.fadeDuration = 0.5f;
      const float midFadeIn = EvaluateEmitterIntensity(blinkMat, 0.25f);
      const float midFadeOut = EvaluateEmitterIntensity(blinkMat, 2.25f);
      Require(midFadeIn > 0.25f && midFadeIn < 0.95f,
              "Blink fade-in midpoint must lie strictly between minIntensity and 1.0");
      Require(midFadeOut > 0.25f && midFadeOut < 0.95f,
              "Blink fade-out midpoint must lie strictly between minIntensity and 1.0");

      // Pulse mode: starts at 1.0, hits minIntensity at half period, returns to 1.0
      LightingMaterial pulseMat;
      pulseMat.emissionStrength = 4.0f;
      pulseMat.emitterMode = LightEmitterMode::Pulse;
      pulseMat.pulseSpeed = 0.5f; // 2s period
      pulseMat.minIntensity = 0.1f;
      Require(near(EvaluateEmitterIntensity(pulseMat, 0.0f), 1.0f), "Pulse at t=0 must be 1.0");
      Require(near(EvaluateEmitterIntensity(pulseMat, 1.0f), 0.1f),
              "Pulse at half period must reach minIntensity");
      Require(near(EvaluateEmitterIntensity(pulseMat, 2.0f), 1.0f),
              "Pulse at full period must return to 1.0");

      // Flicker mode: deterministic and bounded in [minIntensity, 1.0]
      LightingMaterial flickerMat;
      flickerMat.emissionStrength = 6.0f;
      flickerMat.emitterMode = LightEmitterMode::Flicker;
      flickerMat.pulseSpeed = 1.5f;
      flickerMat.minIntensity = 0.15f;
      float minSeen = 2.0f;
      float maxSeen = -1.0f;
      for (int i = 0; i < 100; ++i)
      {
         const float t = static_cast< float >(i) * 0.05f;
         const float v1 = EvaluateEmitterIntensity(flickerMat, t);
         const float v2 = EvaluateEmitterIntensity(flickerMat, t);
         Require(near(v1, v2, 1e-6f), "Flicker must be strictly deterministic for time reversal");
         Require(v1 >= 0.15f - 1e-5f && v1 <= 1.0f + 1e-5f,
                 "Flicker must remain bounded within [minIntensity, 1.0]");
         minSeen = std::min(minSeen, v1);
         maxSeen = std::max(maxSeen, v1);
      }
      Require(maxSeen - minSeen > 0.2f, "Flicker must visibly vary brightness over time");

      // Zero emission strength must report HasDynamicLight == false even when configured
      flickerMat.emissionStrength = 0.0f;
      Require(!HasDynamicLight(flickerMat), "Zero-emission material must not be marked dynamic");
   }

   // Cone direction & dynamic rotation (None, Spin, Sweep) + PackConeParameters
   {
      const auto near = [](float a, float b, float eps = 1e-3f) { return std::abs(a - b) <= eps; };

      LightingMaterial coneMat;
      coneMat.emissionStrength = 10.0f;
      coneMat.coneAngle = 60.0f;
      coneMat.coneSoftness = 0.4f;
      coneMat.coneDirection = 30.0f;
      Require(HasCone(coneMat), "60-degree cone must report HasCone == true");
      Require(!HasDynamicLight(coneMat), "Static non-rotating cone must not be dynamic");
      Require(near(EvaluateEmitterConeDirectionDeg(coneMat, 5.0f), 30.0f),
              "None rotation mode must hold coneDirection");

      coneMat.rotationMode = LightRotationMode::Spin;
      coneMat.rotationSpeed = 90.0f;
      Require(HasDynamicLight(coneMat), "Spinning cone must report HasDynamicLight == true");
      Require(near(EvaluateEmitterConeDirectionDeg(coneMat, 2.0f), 210.0f),
              "Spin mode must rotate linearly at rotationSpeed deg/s");

      coneMat.rotationMode = LightRotationMode::Sweep;
      coneMat.sweepAngle = 45.0f;
      coneMat.rotationSpeed = 45.0f; // angularFreq = 1 rad/s
      Require(near(EvaluateEmitterConeDirectionDeg(coneMat, 0.0f), 30.0f),
              "Sweep at t=0 must point along coneDirection");
      Require(near(EvaluateEmitterConeDirectionDeg(coneMat, std::numbers::pi_v< float > * 0.5f),
                   75.0f, 1e-2f),
              "Sweep must reach coneDirection + sweepAngle at quarter cycle");
      Require(near(EvaluateEmitterConeDirectionDeg(coneMat, std::numbers::pi_v< float > * 1.5f),
                   -15.0f, 1e-2f),
              "Sweep must reach coneDirection - sweepAngle at three-quarter cycle");

      glm::mat4 mat = glm::column(glm::mat4(1.0f), 3, glm::vec4{10.0f, 20.0f, 0.0f, 1.0f});
      PackConeParameters(mat, 0.5f, 0.75f, 0.3f);
      const auto packedRow = glm::row(mat, 3);
      const auto translationCol = glm::column(mat, 3);
      Require(near(packedRow.x, 0.5f) && near(packedRow.y, 0.75f) && near(packedRow.z, 0.3f)
                 && near(translationCol.x, 10.0f) && near(packedRow.w, 1.0f),
              "PackConeParameters must store cone values in bottom row without touching transform");
      PackConeParameters(mat, 0.0f, std::numbers::pi_v< float >, 0.5f);
      Require(near(glm::row(mat, 3).y, 0.0f),
              "Full 360 cone half-angle (>= pi) must pack as 0 (omni)");
   }

   // JSON round-trip & backward compatibility for extended LightingMaterial fields
   {
      LightingMaterial dynamicMat;
      dynamicMat.emissionColor = {1.0f, 0.3f, 0.1f};
      dynamicMat.emissionStrength = 15.0f;
      dynamicMat.opacity = 0.5f;
      dynamicMat.receivesLight = true;
      dynamicMat.hideSprite = true;
      dynamicMat.emitterMode = LightEmitterMode::Blink;
      dynamicMat.onDuration = 2.5f;
      dynamicMat.offDuration = 0.75f;
      dynamicMat.fadeDuration = 0.25f;
      dynamicMat.phaseOffset = 1.25f;
      dynamicMat.minIntensity = 0.15f;
      dynamicMat.pulseSpeed = 2.0f;
      dynamicMat.coneAngle = 75.0f;
      dynamicMat.coneSoftness = 0.35f;
      dynamicMat.coneDirection = -45.0f;
      dynamicMat.rotationMode = LightRotationMode::Sweep;
      dynamicMat.rotationSpeed = 60.0f;
      dynamicMat.sweepAngle = 50.0f;
      dynamicMat.lightElevation = 0.65f;
      dynamicMat.lightRadius = 500.0f;
      dynamicMat.ignoreHostOccluder = true;
      Require(UsesDirectLightPass(dynamicMat),
              "Mounted/elevated emitting material must report UsesDirectLightPass == true");

      const auto restoredDynamic = ReadLightingMaterial(WriteLightingMaterial(dynamicMat));
      Require(restoredDynamic.hideSprite == dynamicMat.hideSprite
                 && restoredDynamic.emitterMode == LightEmitterMode::Blink
                 && restoredDynamic.onDuration == dynamicMat.onDuration
                 && restoredDynamic.offDuration == dynamicMat.offDuration
                 && restoredDynamic.fadeDuration == dynamicMat.fadeDuration
                 && restoredDynamic.phaseOffset == dynamicMat.phaseOffset
                 && restoredDynamic.minIntensity == dynamicMat.minIntensity
                 && restoredDynamic.coneAngle == dynamicMat.coneAngle
                 && restoredDynamic.coneSoftness == dynamicMat.coneSoftness
                 && restoredDynamic.coneDirection == dynamicMat.coneDirection
                 && restoredDynamic.rotationMode == LightRotationMode::Sweep
                 && restoredDynamic.rotationSpeed == dynamicMat.rotationSpeed
                 && restoredDynamic.sweepAngle == dynamicMat.sweepAngle
                 && restoredDynamic.lightElevation == dynamicMat.lightElevation
                 && restoredDynamic.lightRadius == dynamicMat.lightRadius
                 && restoredDynamic.ignoreHostOccluder == dynamicMat.ignoreHostOccluder,
              "Extended LightingMaterial emitter/cone/rotation fields must round-trip through JSON");

      const auto legacyLoaded = ReadLightingMaterial({
         {"emission_color", {1.0f, 1.0f, 1.0f}},
         {"emission_strength", 5.0f},
         {"opacity", 0.0f},
         {"receives_light", true},
      });
      Require(!legacyLoaded.hideSprite && !UsesDirectLightPass(legacyLoaded)
                 && legacyLoaded.lightElevation == 0.0f && !legacyLoaded.ignoreHostOccluder
                 && legacyLoaded.emitterMode == LightEmitterMode::Static
                 && !HasCone(legacyLoaded)
                 && legacyLoaded.rotationMode == LightRotationMode::None,
              "Legacy lighting JSON must default to visible static omnidirectional emitter");
   }

   std::cout << "Lighting settings, persistence, and cascade layout passed\n";
}
catch (const std::exception& error)
{
   std::cerr << error.what() << '\n';
   return EXIT_FAILURE;
}
catch (...)
{
   std::cerr << "Unexpected exception\n";
   return EXIT_FAILURE;
}
