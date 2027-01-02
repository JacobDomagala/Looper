#include "config.hpp"
#include "logger.hpp"
#include "utils/file_manager.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fmt/format.h>
#include <fstream>

namespace looper {

namespace {

Config&
MutableConfig()
{
   static Config instance{};
   return instance;
}

constexpr int32_t CONFIG_MIN_WINDOW_EXTENT = 320;
constexpr int32_t CONFIG_MAX_WINDOW_EXTENT = 16384;
constexpr float CONFIG_MIN_UI_SCALE = 0.5f;
constexpr float CONFIG_MAX_UI_SCALE = 4.0f;
constexpr uint32_t CONFIG_MIN_LIGHTING_RESOLUTION = 256u;
constexpr uint32_t CONFIG_MAX_LIGHTING_RESOLUTION = 4096u;

std::string
ConfigToLower(std::string_view value)
{
   std::string result(value);
   std::ranges::transform(result, result.begin(),
                          [](unsigned char c) { return static_cast< char >(std::tolower(c)); });
   return result;
}

bool
ConfigIsKeyword(const nlohmann::json& value, std::string_view keyword)
{
   return value.is_string() && ConfigToLower(value.get< std::string >()) == ConfigToLower(keyword);
}

// Accepts {"Width": W, "Height": H}, [W, H] or "WxH".
std::optional< glm::ivec2 >
ConfigReadExtent(const nlohmann::json& value)
{
   glm::ivec2 extent = {};
   if (value.is_object() && value.contains("Width") && value.contains("Height")
       && value.at("Width").is_number_integer() && value.at("Height").is_number_integer())
   {
      extent = {value.at("Width").get< int32_t >(), value.at("Height").get< int32_t >()};
   }
   else if (value.is_array() && value.size() == 2 && value.at(0).is_number_integer()
            && value.at(1).is_number_integer())
   {
      extent = {value.at(0).get< int32_t >(), value.at(1).get< int32_t >()};
   }
   else if (value.is_string())
   {
      const auto text = ConfigToLower(value.get< std::string >());
      const auto separator = text.find('x');
      if (separator == std::string::npos)
      {
         return std::nullopt;
      }
      try
      {
         size_t parsedW = 0;
         size_t parsedH = 0;
         const auto widthText = text.substr(0, separator);
         const auto heightText = text.substr(separator + 1);
         extent = {std::stoi(widthText, &parsedW), std::stoi(heightText, &parsedH)};
         if (parsedW != widthText.size() || parsedH != heightText.size())
         {
            return std::nullopt;
         }
      }
      catch (const std::exception&)
      {
         return std::nullopt;
      }
   }
   else
   {
      return std::nullopt;
   }

   if (extent.x < CONFIG_MIN_WINDOW_EXTENT || extent.y < CONFIG_MIN_WINDOW_EXTENT
       || extent.x > CONFIG_MAX_WINDOW_EXTENT || extent.y > CONFIG_MAX_WINDOW_EXTENT)
   {
      return std::nullopt;
   }
   return extent;
}

void
ConfigParseDisplay(const nlohmann::json& json, DisplayConfig& display, std::string_view section,
                   std::vector< std::string >& warnings)
{
   if (!json.is_object())
   {
      warnings.push_back(fmt::format("{} must be an object", section));
      return;
   }

   if (json.contains("Mode"))
   {
      const auto& value = json.at("Mode");
      const auto mode = value.is_string() ? WindowModeFromString(value.get< std::string >())
                                          : std::nullopt;
      if (mode)
      {
         display.mode = *mode;
      }
      else
      {
         warnings.push_back(fmt::format(
            R"({}.Mode must be "Windowed", "Borderless" or "Fullscreen"; using "{}")", section,
            WindowModeToString(display.mode)));
      }
   }

   if (json.contains("Resolution"))
   {
      const auto& value = json.at("Resolution");
      if (ConfigIsKeyword(value, "Native"))
      {
         display.resolution = std::nullopt;
      }
      else if (const auto extent = ConfigReadExtent(value))
      {
         display.resolution = extent;
      }
      else
      {
         warnings.push_back(fmt::format(
            R"({}.Resolution must be "Native", "WIDTHxHEIGHT" or {{"Width", "Height"}} between {} and {}; keeping the default)",
            section, CONFIG_MIN_WINDOW_EXTENT, CONFIG_MAX_WINDOW_EXTENT));
      }
   }

   if (json.contains("Monitor"))
   {
      const auto& value = json.at("Monitor");
      if (value.is_number_integer() && value.get< int32_t >() >= 0)
      {
         display.monitor = value.get< int32_t >();
      }
      else
      {
         warnings.push_back(fmt::format("{}.Monitor must be a non-negative integer", section));
      }
   }

   if (json.contains("RefreshRate"))
   {
      const auto& value = json.at("RefreshRate");
      if (ConfigIsKeyword(value, "Native"))
      {
         display.refreshRate = std::nullopt;
      }
      else if (value.is_number_integer() && value.get< int32_t >() > 0)
      {
         display.refreshRate = value.get< int32_t >();
      }
      else
      {
         warnings.push_back(
            fmt::format(R"({}.RefreshRate must be "Native" or a positive integer)", section));
      }
   }

   if (json.contains("Resizable"))
   {
      const auto& value = json.at("Resizable");
      if (value.is_boolean())
      {
         display.resizable = value.get< bool >();
      }
      else
      {
         warnings.push_back(fmt::format("{}.Resizable must be a boolean", section));
      }
   }

   if (json.contains("UIScale"))
   {
      const auto& value = json.at("UIScale");
      if (ConfigIsKeyword(value, "Auto"))
      {
         display.uiScale = std::nullopt;
      }
      else if (value.is_number() && std::isfinite(value.get< float >())
               && value.get< float >() >= CONFIG_MIN_UI_SCALE
               && value.get< float >() <= CONFIG_MAX_UI_SCALE)
      {
         display.uiScale = value.get< float >();
      }
      else
      {
         warnings.push_back(fmt::format(R"({}.UIScale must be "Auto" or a number in [{}, {}])",
                                        section, CONFIG_MIN_UI_SCALE, CONFIG_MAX_UI_SCALE));
      }
   }

   if (json.contains("ViewHeight"))
   {
      const auto& value = json.at("ViewHeight");
      if (value.is_number() && std::isfinite(value.get< float >())
          && (value.get< float >() == 0.0f
              || (value.get< float >() >= static_cast< float >(CONFIG_MIN_WINDOW_EXTENT) / 4.0f
                  && value.get< float >() <= static_cast< float >(CONFIG_MAX_WINDOW_EXTENT))))
      {
         display.viewHeight = value.get< float >();
      }
      else
      {
         warnings.push_back(fmt::format(
            "{}.ViewHeight must be 0 (pixel-sized world) or a number in [{}, {}]", section,
            CONFIG_MIN_WINDOW_EXTENT / 4, CONFIG_MAX_WINDOW_EXTENT));
      }
   }
}

} // namespace

std::string_view
WindowModeToString(WindowMode mode)
{
   switch (mode)
   {
      case WindowMode::Borderless:
         return "Borderless";
      case WindowMode::Fullscreen:
         return "Fullscreen";
      case WindowMode::Windowed:
      default:
         return "Windowed";
   }
}

std::optional< WindowMode >
WindowModeFromString(std::string_view mode)
{
   const auto lower = ConfigToLower(mode);
   if (lower == "windowed")
   {
      return WindowMode::Windowed;
   }
   if (lower == "borderless")
   {
      return WindowMode::Borderless;
   }
   if (lower == "fullscreen")
   {
      return WindowMode::Fullscreen;
   }
   return std::nullopt;
}

ConfigParseResult
ParseConfig(const nlohmann::json& json)
{
   ConfigParseResult result;
   auto& config = result.config;
   auto& warnings = result.warnings;

   if (!json.is_object())
   {
      warnings.emplace_back("Config root must be an object; using defaults");
      return result;
   }

   if (json.contains("Display"))
   {
      DisplayConfig shared = {};
      ConfigParseDisplay(json.at("Display"), shared, "Display", warnings);
      config.editorDisplay = shared;
      config.gameDisplay = shared;
   }

   if (json.contains("Editor") && json.at("Editor").is_object()
       && json.at("Editor").contains("Display"))
   {
      ConfigParseDisplay(json.at("Editor").at("Display"), config.editorDisplay, "Editor.Display",
                         warnings);
   }

   if (json.contains("Game") && json.at("Game").is_object())
   {
      const auto& game = json.at("Game");
      if (game.contains("Display"))
      {
         ConfigParseDisplay(game.at("Display"), config.gameDisplay, "Game.Display", warnings);
      }
      if (game.contains("Level"))
      {
         if (game.at("Level").is_string() && !game.at("Level").get< std::string >().empty())
         {
            config.game.level = game.at("Level").get< std::string >();
         }
         else
         {
            warnings.emplace_back("Game.Level must be a non-empty string");
         }
      }
   }

   if (json.contains("Lighting") && json.at("Lighting").is_object())
   {
      const auto& lighting = json.at("Lighting");
      if (lighting.contains("MaxResolution"))
      {
         const auto& value = lighting.at("MaxResolution");
         if (value.is_number_integer() && value.get< int64_t >() >= CONFIG_MIN_LIGHTING_RESOLUTION
             && value.get< int64_t >() <= CONFIG_MAX_LIGHTING_RESOLUTION)
         {
            config.lighting.maxResolution = value.get< uint32_t >();
         }
         else
         {
            warnings.push_back(fmt::format("Lighting.MaxResolution must be an integer in [{}, {}]",
                                           CONFIG_MIN_LIGHTING_RESOLUTION,
                                           CONFIG_MAX_LIGHTING_RESOLUTION));
         }
      }
   }

   if (json.contains("Audio") && json.at("Audio").is_object())
   {
      const auto& audioJson = json.at("Audio");
      const auto parseVol = [&](const char* key, float& target) {
         if (!audioJson.contains(key))
         {
            return;
         }
         const auto& val = audioJson.at(key);
         if (val.is_number() && std::isfinite(val.get< float >()) && val.get< float >() >= 0.0f
             && val.get< float >() <= 2.0f)
         {
            target = val.get< float >();
         }
         else
         {
            warnings.push_back(fmt::format("Audio.{} must be a number in [0.0, 2.0]", key));
         }
      };
      parseVol("MasterVolume", config.audio.masterVolume);
      parseVol("SfxVolume", config.audio.sfxVolume);
      parseVol("MusicVolume", config.audio.musicVolume);
      parseVol("AmbientVolume", config.audio.ambientVolume);
      if (audioJson.contains("Muted"))
      {
         if (audioJson.at("Muted").is_boolean())
         {
            config.audio.muted = audioJson.at("Muted").get< bool >();
         }
         else
         {
            warnings.emplace_back("Audio.Muted must be a boolean");
         }
      }
      config.audio = audio::SanitizeAudioSettings(config.audio);
   }

   if (json.contains("Simulation") && json.at("Simulation").is_object())
   {
      const auto& simulation = json.at("Simulation");
      if (simulation.contains("TargetFPS"))
      {
         const auto& value = simulation.at("TargetFPS");
         if (value.is_number() && std::isfinite(value.get< float >())
             && value.get< float >() >= 30.0f && value.get< float >() <= 1000.0f)
         {
            config.simulation.targetFps = value.get< float >();
         }
         else
         {
            warnings.emplace_back("Simulation.TargetFPS must be a number in [30, 1000]");
         }
      }
      if (simulation.contains("RewindSeconds"))
      {
         const auto& value = simulation.at("RewindSeconds");
         if (value.is_number() && std::isfinite(value.get< float >())
             && value.get< float >() >= 0.5f && value.get< float >() <= 30.0f)
         {
            config.simulation.rewindSeconds = value.get< float >();
         }
         else
         {
            warnings.emplace_back("Simulation.RewindSeconds must be a number in [0.5, 30]");
         }
      }
      if (simulation.contains("RewindRechargeRate"))
      {
         const auto& value = simulation.at("RewindRechargeRate");
         if (value.is_number() && std::isfinite(value.get< float >())
             && value.get< float >() >= 0.05f && value.get< float >() <= 1.0f)
         {
            config.simulation.rewindRechargeRate = value.get< float >();
         }
         else
         {
            warnings.emplace_back("Simulation.RewindRechargeRate must be a number in [0.05, 1.0]");
         }
      }
      if (simulation.contains("RewindFrames"))
      {
         const auto& value = simulation.at("RewindFrames");
         if (value.is_number_integer() && value.get< int64_t >() >= 2
             && value.get< int64_t >() <= 100000)
         {
            config.simulation.rewindFrames = value.get< int32_t >();
         }
         else
         {
            warnings.emplace_back("Simulation.RewindFrames must be an integer in [2, 100000]");
         }
      }
   }

   return result;
}

nlohmann::json
DisplayConfigToJson(const DisplayConfig& display)
{
   const nlohmann::json resolutionJson =
      display.resolution
         ? nlohmann::json{{"Width", display.resolution->x}, {"Height", display.resolution->y}}
         : nlohmann::json("Native");
   const nlohmann::json refreshJson =
      display.refreshRate ? nlohmann::json(*display.refreshRate) : nlohmann::json("Native");
   const nlohmann::json uiScaleJson =
      display.uiScale ? nlohmann::json(*display.uiScale) : nlohmann::json("Auto");

   return {
      {"Mode", WindowModeToString(display.mode)},
      {"Resolution", resolutionJson},
      {"Monitor", display.monitor},
      {"RefreshRate", refreshJson},
      {"Resizable", display.resizable},
      {"UIScale", uiScaleJson},
      {"ViewHeight", display.viewHeight},
   };
}

std::filesystem::path
GetDefaultConfigPath()
{
   return ASSETS_DIR / "config.json";
}

const Config&
LoadConfig(const std::filesystem::path& path)
{
   const auto configPath = path.empty() ? GetDefaultConfigPath() : path;
   auto& config = MutableConfig();

   std::ifstream file(configPath);
   if (!file.is_open())
   {
      Logger::Warn("Config file {} not found, using defaults", configPath.string());
      config = Config{};
      return config;
   }

   const auto json = nlohmann::json::parse(file, nullptr, false, true);
   if (json.is_discarded())
   {
      Logger::Warn("Config file {} is not valid JSON, using defaults", configPath.string());
      config = Config{};
      return config;
   }

   const auto result = ParseConfig(json);
   for (const auto& warning : result.warnings)
   {
      Logger::Warn("Config {}: {}", configPath.string(), warning);
   }

   config = result.config;
   Logger::Info("Loaded config {} (editor: {}, game: {})", configPath.string(),
                DisplayConfigToJson(config.editorDisplay).dump(),
                DisplayConfigToJson(config.gameDisplay).dump());
   return config;
}

const Config&
LoadConfigFromArgs(int argc, const char* const* argv)
{
   std::filesystem::path configPath = {};
   constexpr std::string_view option = "--config";
   for (int i = 1; i < argc; ++i)
   {
      const std::string_view arg = argv[i];
      if (arg == option && (i + 1) < argc)
      {
         configPath = argv[++i];
      }
      else if (arg.starts_with(option) && arg.size() > option.size()
               && arg.at(option.size()) == '=')
      {
         configPath = arg.substr(option.size() + 1);
      }
      else
      {
         Logger::Warn("Ignoring unknown argument '{}'. Usage: [--config <path>]", arg);
      }
   }

   return LoadConfig(configPath);
}

const Config&
GetConfig()
{
   return MutableConfig();
}

void
SetConfig(const Config& config)
{
   MutableConfig() = config;
}

float
ComputeUIScale(const glm::vec2& windowSize, const glm::vec2& contentScale,
               const glm::vec2& framebufferScale, std::optional< float > configuredScale)
{
   if (configuredScale && std::isfinite(*configuredScale))
   {
      return std::clamp(*configuredScale, CONFIG_MIN_UI_SCALE, CONFIG_MAX_UI_SCALE);
   }

   const float fbScale = std::max(framebufferScale.y, 1.0f);
   const float dpiScale =
      (std::isfinite(contentScale.y) && contentScale.y > 0.0f) ? (contentScale.y / fbScale) : 1.0f;
   const float heightScale = (windowSize.y > 0.0f) ? (windowSize.y / 1080.0f) : 1.0f;

   return std::clamp(std::max(dpiScale, heightScale), 1.0f, 3.0f);
}

} // namespace looper
