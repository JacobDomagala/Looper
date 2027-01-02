#include "renderer/fog_of_war.hpp"
#include "renderer/fog_of_war_json.hpp"

#include <cmath>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <limits>

namespace {

int gFailures = 0;

void
Check(bool condition, const char* expr, int line)
{
   if (!condition)
   {
      std::cerr << "FAIL line " << line << ": " << expr << '\n';
      ++gFailures;
   }
}

#define CHECK(expr) Check((expr), #expr, __LINE__)

void
TestDefaultsAndSanitize()
{
   const looper::renderer::FogOfWarSettings defaults;
   CHECK(defaults.enabled);
   CHECK(defaults.exploreMemory);
   CHECK(defaults.hideEnemiesOutsideFov);
   CHECK(std::abs(defaults.viewDistance - 0.0f) < 1e-4f);
   CHECK(defaults.exploredBrightness > 0.05f && defaults.exploredBrightness < 0.6f);
   CHECK(defaults.wallRevealDepth > 0.0f);
   CHECK(defaults.wallOpacityThreshold >= 0.7f && defaults.wallOpacityThreshold <= 0.9f);
   CHECK(looper::renderer::FogOfWarSettingsEqual(defaults,
                                                 looper::renderer::SanitizeFogOfWar(defaults)));

   looper::renderer::FogOfWarSettings bad;
   bad.viewDistance = -50.0f;
   bad.exploredBrightness = 5.0f;
   bad.exploredDesaturation = std::numeric_limits< float >::infinity();
   bad.wallRevealDepth = std::numeric_limits< float >::quiet_NaN();
   bad.wallOpacityThreshold = -1.0f;
   bad.shadowSoftness = 3.0f;

   const auto clean = looper::renderer::SanitizeFogOfWar(bad);
   CHECK(std::abs(clean.viewDistance - 0.0f) < 1e-4f);
   CHECK(std::abs(clean.exploredBrightness - 1.0f) < 1e-4f);
   CHECK(std::abs(clean.exploredDesaturation - 0.72f) < 1e-4f);
   CHECK(std::abs(clean.wallRevealDepth - 40.0f) < 1e-4f);
   CHECK(std::abs(clean.wallOpacityThreshold - 0.1f) < 1e-4f);
   CHECK(std::abs(clean.shadowSoftness - 1.0f) < 1e-4f);
}

void
TestJsonRoundTrip()
{
   // Missing FOG_OF_WAR object defaults to enabled 360-degree Fog of War with explore memory.
   const auto fromEmpty = looper::renderer::ReadFogOfWarSettings(nlohmann::json::object());
   CHECK(fromEmpty.enabled);
   CHECK(fromEmpty.exploreMemory);
   CHECK(fromEmpty.hideEnemiesOutsideFov);
   CHECK(looper::renderer::FogOfWarSettingsEqual(fromEmpty, looper::renderer::FogOfWarSettings{}));

   looper::renderer::FogOfWarSettings custom;
   custom.enabled = false;
   custom.exploreMemory = false;
   custom.hideEnemiesOutsideFov = false;
   custom.viewDistance = 1200.0f;
   custom.exploredBrightness = 0.32f;
   custom.exploredDesaturation = 0.6f;
   custom.wallRevealDepth = 64.0f;
   custom.wallOpacityThreshold = 0.8f;
   custom.shadowSoftness = 0.5f;

   const auto encoded = looper::renderer::WriteFogOfWarSettings(custom);
   const auto decoded = looper::renderer::ReadFogOfWarSettings(encoded);
   CHECK(looper::renderer::FogOfWarSettingsEqual(custom, decoded));

   auto modified = decoded;
   modified.wallRevealDepth += 10.0f;
   CHECK(!looper::renderer::FogOfWarSettingsEqual(custom, modified));
}

void
TestFogRange()
{
   const glm::vec2 viewer{100.0f, 100.0f};
   looper::renderer::FogOfWarSettings unlimited;
   unlimited.viewDistance = 0.0f;
   CHECK(looper::renderer::IsPointWithinFogRange(viewer, {5000.0f, 5000.0f}, unlimited));
   CHECK(looper::renderer::IsPointWithinFogRange(viewer, {-5000.0f, -5000.0f}, unlimited));

   looper::renderer::FogOfWarSettings limited;
   limited.viewDistance = 500.0f;
   CHECK(looper::renderer::IsPointWithinFogRange(viewer, {400.0f, 100.0f}, limited));
   CHECK(looper::renderer::IsPointWithinFogRange(viewer, {-300.0f, 100.0f}, limited));
   CHECK(!looper::renderer::IsPointWithinFogRange(viewer, {700.0f, 100.0f}, limited));
}

} // namespace

int
main()
try
{
   TestDefaultsAndSanitize();
   TestJsonRoundTrip();
   TestFogRange();

   if (gFailures > 0)
   {
      std::cerr << gFailures << " fog of war test(s) failed\n";
      return EXIT_FAILURE;
   }

   std::cout << "Fog of war settings and range tests passed\n";
   return EXIT_SUCCESS;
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
