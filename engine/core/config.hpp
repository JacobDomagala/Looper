#pragma once

#include "audio/audio_engine.hpp"

#include <glm/glm.hpp>
#undef max
#undef min
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace looper {

enum class WindowMode : uint8_t
{
   // Regular decorated window. Uses 'Resolution' (clamped to the monitor's work area).
   Windowed = 0,
   // Window covering the whole monitor at its current video mode (no mode switch).
   Borderless,
   // Exclusive fullscreen. Switches the monitor to 'Resolution' and 'RefreshRate'.
   Fullscreen
};

[[nodiscard]] std::string_view
WindowModeToString(WindowMode mode);

[[nodiscard]] std::optional< WindowMode >
WindowModeFromString(std::string_view mode);

struct DisplayConfig
{
   WindowMode mode = WindowMode::Windowed;

   // Window or fullscreen video mode size in screen coordinates. Empty means the monitor's
   // native resolution ("Native" in the config file).
   std::optional< glm::ivec2 > resolution = glm::ivec2{1920, 1080};

   // Index into the list of connected monitors (0 = primary).
   int32_t monitor = 0;

   // Exclusive fullscreen refresh rate in Hz. Empty means the highest rate available for the
   // selected resolution ("Native" in the config file).
   std::optional< int32_t > refreshRate = std::nullopt;

   // Allow resizing (and maximizing) the window in 'Windowed' mode.
   bool resizable = true;

   // Editor UI scale. Empty means pick one based on monitor DPI and window height ("Auto").
   std::optional< float > uiScale = std::nullopt;

   // World units visible vertically at default zoom. Keeps level framing identical across
   // resolutions, so 4K shows the same area as 1080p, only sharper. 0 maps one world unit to one
   // screen pixel (the area you see grows with the resolution).
   float viewHeight = 1080.0f;
};

struct LightingConfig
{
   // Longest axis of the radiance cascades buffer, in pixels. Lighting is computed at up to 2/3
   // of the framebuffer resolution and capped by this value.
   uint32_t maxResolution = 1280u;
};

struct SimulationConfig
{
   // Fixed simulation/frame rate for the game and editor loops.
   float targetFps = 144.0f;

   // Maximum rewind capacity in seconds (default 3.0s, independent of TargetFPS).
   float rewindSeconds = 3.0f;

   // Seconds of rewind charge regained per second of forward gameplay (< 1.0 recharges slower).
   float rewindRechargeRate = 0.35f;

   // Legacy frame-based rewind setting kept for backwards compatibility with older configs.
   int32_t rewindFrames = 500;

   [[nodiscard]] int32_t
   MaxRewindFrames() const
   {
      const float safeFps = std::max(targetFps, 1.0f);
      const float safeSeconds = std::max(rewindSeconds, 0.5f);
      return std::max(static_cast< int32_t >(std::ceil(safeSeconds * safeFps)) + 1, 2);
   }

   [[nodiscard]] float
   TargetTimeS() const
   {
      return 1.0f / targetFps;
   }

   [[nodiscard]] float
   TargetTimeMs() const
   {
      return TargetTimeS() * 1000.0f;
   }

   [[nodiscard]] float
   TargetTimeMicro() const
   {
      return TargetTimeS() * 1000000.0f;
   }
};

struct GameConfig
{
   // Level loaded when running the game standalone (relative to assets/levels).
   std::string level = "RelayMarket.dgl";
};

struct Config
{
   DisplayConfig editorDisplay = {};
   DisplayConfig gameDisplay = {};
   LightingConfig lighting = {};
   SimulationConfig simulation = {};
   GameConfig game = {};
   audio::AudioSettings audio = {};
};

struct ConfigParseResult
{
   Config config = {};
   std::vector< std::string > warnings = {};
};

/**
 * \brief Build a Config from JSON. Missing keys keep their defaults and invalid values are
 * reported in 'warnings' (and replaced with defaults), so a broken config never stops startup.
 *
 * Top-level "Display" applies to both applications, "Editor"/"Game" -> "Display" override it.
 */
[[nodiscard]] ConfigParseResult
ParseConfig(const nlohmann::json& json);

[[nodiscard]] nlohmann::json
DisplayConfigToJson(const DisplayConfig& display);

// Default config file location (assets/config.json).
[[nodiscard]] std::filesystem::path
GetDefaultConfigPath();

/**
 * \brief Load the global config from 'path' (or the default location if empty).
 * A missing or malformed file logs a warning and falls back to defaults.
 */
const Config&
LoadConfig(const std::filesystem::path& path = {});

/**
 * \brief Parse '--config <path>' (or '--config=<path>') from the command line and load it.
 */
const Config&
LoadConfigFromArgs(int argc, const char* const* argv);

// Currently loaded config (defaults if LoadConfig was never called).
[[nodiscard]] const Config&
GetConfig();

// Replace the global config (mainly for tests).
void
SetConfig(const Config& config);

/**
 * \brief Compute the logical UI scale factor for the editor.
 * Returns the explicit configured scale when set; otherwise scales automatically from the
 * monitor DPI and logical window height relative to a 1080p baseline.
 */
[[nodiscard]] float
ComputeUIScale(const glm::vec2& windowSize, const glm::vec2& contentScale,
               const glm::vec2& framebufferScale, std::optional< float > configuredScale);

} // namespace looper
