#include "renderer/lighting_json.hpp"
#include "renderer/types.hpp"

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
   Require(PackOptionalTextureIDs(-1, -1) == 0.0f,
           "Missing optional normal and height IDs must pack to zero");
   Require(PackOptionalTextureIDs(0, -1) == 1.0f,
           "Normal-only packing must remain backwards compatible");
   {
      const auto packed = static_cast< uint32_t >(PackOptionalTextureIDs(42, 317));
      Require((packed & 0xFFFU) == 43U && ((packed >> 12U) & 0xFFFU) == 318U,
              "Packed normal and height texture IDs must round-trip exactly through float");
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
