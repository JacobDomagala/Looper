#include "core/config.hpp"
#include "renderer/camera/camera.hpp"
#include "renderer/lighting.hpp"

#include <cmath>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

void
Require(bool condition, std::string_view message)
{
   if (!condition)
   {
      throw std::runtime_error(std::string{message});
   }
}

bool
Near(float a, float b, float eps = 1e-3f)
{
   return std::abs(a - b) <= eps;
}

void
TestDefaultConfigFile()
{
   const auto& config = looper::LoadConfig();
   Require(config.editorDisplay.mode == looper::WindowMode::Windowed,
           "Default editor mode in config.json must be Windowed");
   Require(config.gameDisplay.mode == looper::WindowMode::Borderless,
           "Default game mode in config.json must be Borderless");
   Require(!config.editorDisplay.resolution.has_value(),
           "Default editor resolution in config.json must be Native");
   Require(!config.gameDisplay.resolution.has_value(),
           "Default game resolution in config.json must be Native");
   Require(config.lighting.maxResolution == 2560u,
           "Default lighting max resolution in config.json must support 4K (2560)");
   Require(Near(config.simulation.targetFps, 144.0f),
           "Default target FPS in config.json must be 144");
   Require(config.simulation.rewindFrames == 500,
           "Default rewind frames in config.json must be 500");
}

void
TestResolutionFormatsAndOverrides()
{
   const nlohmann::json json = {
      {"Display",
       {{"Mode", "Borderless"},
        {"Resolution", "3840x2160"},
        {"Monitor", 1},
        {"RefreshRate", 120},
        {"Resizable", false},
        {"UIScale", 2.0},
        {"ViewHeight", 1080}}},
      {"Editor",
       {{"Display", {{"Mode", "Windowed"}, {"Resolution", {{"Width", 2560}, {"Height", 1440}}},
                     {"Resizable", true}, {"UIScale", "Auto"}}}}},
      {"Game",
       {{"Display", {{"Mode", "Fullscreen"}, {"Resolution", {3840, 2160}}, {"RefreshRate", "Native"}}},
        {"Level", "MediumLevel.dgl"}}},
      {"Lighting", {{"MaxResolution", 2560}}},
      {"Simulation",
       {{"TargetFPS", 240},
        {"RewindFrames", 1000},
        {"RewindSeconds", 4.5},
        {"RewindRechargeRate", 0.25}}},
   };

   const auto parsed = looper::ParseConfig(json);
   Require(parsed.warnings.empty(), "Valid config must not produce warnings");

   const auto& ed = parsed.config.editorDisplay;
   Require(ed.mode == looper::WindowMode::Windowed, "Editor mode override failed");
   Require(ed.resolution.has_value() && ed.resolution->x == 2560 && ed.resolution->y == 1440,
           "Editor object resolution override failed");
   Require(ed.monitor == 1, "Editor must inherit shared Monitor");
   Require(ed.resizable, "Editor Resizable override failed");
   Require(!ed.uiScale.has_value(), "Editor UIScale Auto override failed");
   Require(Near(ed.viewHeight, 1080.0f), "Editor must inherit shared ViewHeight");

   const auto& gm = parsed.config.gameDisplay;
   Require(gm.mode == looper::WindowMode::Fullscreen, "Game mode override failed");
   Require(gm.resolution.has_value() && gm.resolution->x == 3840 && gm.resolution->y == 2160,
           "Game array 4K resolution override failed");
   Require(!gm.refreshRate.has_value(), "Game RefreshRate Native override failed");
   Require(gm.uiScale.has_value() && Near(*gm.uiScale, 2.0f), "Game must inherit shared UIScale");
   Require(parsed.config.game.level == "MediumLevel.dgl", "Game Level parse failed");

   Require(parsed.config.lighting.maxResolution == 2560u, "Lighting MaxResolution parse failed");
   Require(Near(parsed.config.simulation.targetFps, 240.0f), "Simulation TargetFPS parse failed");
   Require(parsed.config.simulation.rewindFrames == 1000, "Simulation RewindFrames parse failed");
   Require(Near(parsed.config.simulation.rewindSeconds, 4.5f),
           "Simulation RewindSeconds parse failed");
   Require(Near(parsed.config.simulation.rewindRechargeRate, 0.25f),
           "Simulation RewindRechargeRate parse failed");
}

void
TestInvalidConfigFallsBackWithWarnings()
{
   const nlohmann::json bad = {
      {"Display",
       {{"Mode", "Bogus"},
        {"Resolution", "99x99"},
        {"Monitor", -1},
        {"RefreshRate", 0},
        {"Resizable", "yes"},
        {"UIScale", 99.0},
        {"ViewHeight", -5.0}}},
      {"Lighting", {{"MaxResolution", 16}}},
      {"Simulation",
       {{"TargetFPS", 5},
        {"RewindFrames", 1},
        {"RewindSeconds", 0.1},
        {"RewindRechargeRate", 5.0}}},
   };

   const auto parsed = looper::ParseConfig(bad);
   Require(parsed.warnings.size() >= 9u, "Invalid fields must generate warnings");
   Require(parsed.config.editorDisplay.mode == looper::WindowMode::Windowed,
           "Invalid mode must keep default");
   Require(parsed.config.editorDisplay.resolution.has_value()
              && parsed.config.editorDisplay.resolution->x == 1920
              && parsed.config.editorDisplay.resolution->y == 1080,
           "Invalid resolution must keep default 1920x1080");
   Require(parsed.config.lighting.maxResolution == 1280u,
           "Invalid lighting resolution must keep default");
   Require(Near(parsed.config.simulation.targetFps, 144.0f),
           "Invalid TargetFPS must keep default");
   Require(parsed.config.simulation.rewindFrames == 500,
           "Invalid RewindFrames must keep default");
   Require(Near(parsed.config.simulation.rewindSeconds, 3.0f),
           "Invalid RewindSeconds must keep default 3.0");
   Require(Near(parsed.config.simulation.rewindRechargeRate, 0.35f),
           "Invalid RewindRechargeRate must keep default 0.35");
}

void
TestUIScalingAcrossMonitors()
{
   // 1080p Linux/Windows 1x
   Require(Near(looper::ComputeUIScale({1920, 1080}, {1, 1}, {1, 1}, std::nullopt), 1.0f),
           "1080p 1x must yield 1.0 UI scale");
   // 1440p 1x
   Require(Near(looper::ComputeUIScale({2560, 1440}, {1, 1}, {1, 1}, std::nullopt), 4.0f / 3.0f),
           "1440p 1x must yield 1.333 UI scale");
   // 4K Linux X11 1x
   Require(Near(looper::ComputeUIScale({3840, 2160}, {1, 1}, {1, 1}, std::nullopt), 2.0f),
           "4K X11 1x must yield 2.0 UI scale");
   // 4K Windows 150%/200% DPI (windowSize == framebufferSize == 3840x2160)
   Require(Near(looper::ComputeUIScale({3840, 2160}, {2, 2}, {1, 1}, std::nullopt), 2.0f),
           "4K Windows 200% must yield 2.0 UI scale");
   // 4K macOS/Wayland HiDPI (logical 1920x1080, framebuffer 3840x2160, fbScale 2x)
   Require(Near(looper::ComputeUIScale({1920, 1080}, {2, 2}, {2, 2}, std::nullopt), 1.0f),
           "4K HiDPI 2x logical 1080p must keep 1.0 logical UI scale");
   // Explicit user override
   Require(Near(looper::ComputeUIScale({3840, 2160}, {1, 1}, {1, 1}, 1.5f), 1.5f),
           "Explicit UIScale must override auto calculation");
}

void
TestCamera4KFramingAndResize()
{
   looper::renderer::Camera cam;
   cam.Create({100.0f, 50.0f, 0.0f}, {3840, 2160}, looper::renderer::Camera::originalLookAt,
              looper::renderer::Camera::originalUpVec, 5.0f, 1080.0f);

   const auto view4k = cam.GetViewSize();
   Require(Near(view4k.x, 1920.0f) && Near(view4k.y, 1080.0f),
           "4K with ViewHeight=1080 must preserve 1920x1080 world framing");

   // Zoom and resize to ultrawide 3440x1440: zoom level must be preserved and aspect updated.
   cam.Zoom(5.0f);
   const float zoomBefore = cam.GetZoomLevel();
   cam.Resize({3440, 1440});
   Require(Near(cam.GetZoomLevel(), zoomBefore), "Camera::Resize must preserve zoom level");
   const auto viewUltrawide = cam.GetViewSize();
   Require(Near(viewUltrawide.y, 1080.0f) && Near(viewUltrawide.x, 1080.0f * (3440.0f / 1440.0f)),
           "Camera::Resize must adapt horizontal world span to aspect ratio");

   // Verify top-right corner projection maps to NDC (+1, -1) at current zoom.
   const auto halfWorld = viewUltrawide / (2.0f + zoomBefore);
   const glm::vec4 topRightWorld(100.0f + halfWorld.x, 50.0f + halfWorld.y, 0.0f, 1.0f);
   const glm::vec4 ndc = cam.GetProjectionMatrix() * cam.GetViewMatrix() * topRightWorld;
   Require(Near(ndc.x, 1.0f) && Near(ndc.y, -1.0f),
           "Top-right world corner must project to Vulkan NDC (+1, -1)");

   // Pixel-sized world mode (ViewHeight == 0) uses raw window dimensions.
   cam.SetViewHeight(0.0f);
   const auto rawView = cam.GetViewSize();
   Require(Near(rawView.x, 3440.0f) && Near(rawView.y, 1440.0f),
           "ViewHeight=0 must map world units 1:1 to window pixels");
}

} // namespace

int
main()
try
{
   TestDefaultConfigFile();
   TestResolutionFormatsAndOverrides();
   TestInvalidConfigFallsBackWithWarnings();
   TestUIScalingAcrossMonitors();
   TestCamera4KFramingAndResize();
   std::cout << "Config and 4K display tests passed\n";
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
