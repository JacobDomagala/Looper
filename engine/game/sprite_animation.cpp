#include "sprite_animation.hpp"
#include "logger/logger.hpp"
#include "utils/file_manager.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <numbers>

namespace looper {
namespace {

constexpr float MIN_ANIMATION_SPEED = 0.0f;
constexpr float MAX_ANIMATION_SPEED = 5.0f;
constexpr float MIN_SIZE_MULTIPLIER = 0.05f;
constexpr float MAX_SIZE_MULTIPLIER = 16.0f;

float
ReadAnimNumber(const nlohmann::json& json, const char* key, float fallback)
{
   const auto it = json.find(key);
   return it != json.end() && it->is_number() ? it->get< float >() : fallback;
}

uint32_t
ReadAnimUint(const nlohmann::json& json, const char* key, uint32_t fallback)
{
   const auto it = json.find(key);
   if (it != json.end() && it->is_number_integer())
   {
      const auto value = it->get< int64_t >();
      return value >= 0 ? static_cast< uint32_t >(value) : fallback;
   }
   return fallback;
}

bool
ReadAnimBool(const nlohmann::json& json, const char* key, bool fallback)
{
   const auto it = json.find(key);
   return it != json.end() && it->is_boolean() ? it->get< bool >() : fallback;
}

std::string
ReadAnimString(const nlohmann::json& json, const char* key, const std::string& fallback = {})
{
   const auto it = json.find(key);
   return it != json.end() && it->is_string() ? it->get< std::string >() : fallback;
}

float
ParseForwardAngleOffset(const std::string& forward)
{
   constexpr float halfPi = std::numbers::pi_v< float > * 0.5f;
   if (forward == "north")
   {
      return halfPi;
   }
   if (forward == "west")
   {
      return std::numbers::pi_v< float >;
   }
   if (forward == "south")
   {
      return -halfPi;
   }
   return 0.0f;
}

std::string
NormalizeAnimPath(const std::string& path)
{
   return std::filesystem::path(path).lexically_normal().generic_string();
}

std::string
ResolveAtlasTexturePath(const std::filesystem::path& sheetDir, const std::string& fileName)
{
   if (fileName.empty())
   {
      return {};
   }
   return NormalizeAnimPath((sheetDir / fileName).generic_string());
}

} // namespace

std::optional< size_t >
SpriteAnimationSet::FindClipIndex(std::string_view clipName) const
{
   for (size_t i = 0; i < clips.size(); ++i)
   {
      if (clips.at(i).name == clipName)
      {
         return i;
      }
   }
   return std::nullopt;
}

const SpriteAnimationClip*
SpriteAnimationSet::GetClip(std::string_view clipName) const
{
   const auto index = FindClipIndex(clipName);
   return index.has_value() ? &clips.at(*index) : nullptr;
}

std::string
SpriteAnimationSet::GetDefaultClipName() const
{
   if (clips.empty())
   {
      return {};
   }
   if (FindClipIndex("Idle").has_value())
   {
      return "Idle";
   }
   if (FindClipIndex("Hover").has_value())
   {
      return "Hover";
   }
   return clips.front().name;
}

SpriteAnimationConfig
SanitizeSpriteAnimationConfig(SpriteAnimationConfig config)
{
   config.sheetPath = config.sheetPath.empty() ? std::string{} : NormalizeAnimPath(config.sheetPath);
   if (!std::isfinite(config.speed))
   {
      config.speed = 1.0f;
   }
   config.speed = std::clamp(config.speed, MIN_ANIMATION_SPEED, MAX_ANIMATION_SPEED);
   return config;
}

SpriteAnimationConfig
ReadSpriteAnimationConfig(const nlohmann::json& json)
{
   SpriteAnimationConfig config;
   if (!json.is_object())
   {
      return config;
   }

   config.enabled = ReadAnimBool(json, "enabled", false);
   config.sheetPath = ReadAnimString(json, "sheet");
   config.character = ReadAnimString(json, "character");
   config.clip = ReadAnimString(json, "clip");
   config.speed = ReadAnimNumber(json, "speed", 1.0f);
   config.playing = ReadAnimBool(json, "playing", true);
   return SanitizeSpriteAnimationConfig(std::move(config));
}

nlohmann::json
WriteSpriteAnimationConfig(const SpriteAnimationConfig& config)
{
   const auto clean = SanitizeSpriteAnimationConfig(config);
   return {
      {"enabled", clean.enabled},
      {"sheet", clean.sheetPath},
      {"character", clean.character},
      {"clip", clean.clip},
      {"speed", clean.speed},
      {"playing", clean.playing},
   };
}

renderer::SpriteSheetFrame
SanitizeAtlasFrame(renderer::SpriteSheetFrame frame)
{
   if (frame.columns == 0U || frame.rows == 0U)
   {
      return {};
   }

   constexpr uint32_t maxGridDim = 63U;
   constexpr uint32_t maxFrameIndex = 4095U;
   frame.columns = std::min(frame.columns, maxGridDim);
   frame.rows = std::min(frame.rows, maxGridDim);
   if (!frame.IsAtlas())
   {
      frame.frameIndex = 0U;
      return frame;
   }

   const uint32_t totalCells = frame.columns * frame.rows;
   const uint32_t maxValidFrame = std::min(totalCells - 1U, maxFrameIndex);
   frame.frameIndex = std::min(frame.frameIndex, maxValidFrame);
   return frame;
}

renderer::SpriteSheetFrame
ReadAtlasFrame(const nlohmann::json& json)
{
   if (!json.is_object())
   {
      return {};
   }

   renderer::SpriteSheetFrame frame;
   frame.columns = ReadAnimUint(json, "columns", 1U);
   frame.rows = ReadAnimUint(json, "rows", 1U);
   frame.frameIndex = ReadAnimUint(json, "frame", 0U);
   return SanitizeAtlasFrame(frame);
}

nlohmann::json
WriteAtlasFrame(const renderer::SpriteSheetFrame& frame)
{
   const auto clean = SanitizeAtlasFrame(frame);
   return {
      {"columns", clean.columns},
      {"rows", clean.rows},
      {"frame", clean.frameIndex},
   };
}

const SpriteAnimationLibrary::SheetData*
SpriteAnimationLibrary::LoadSheet(const std::string& sheetPath)
{
   if (sheetPath.empty())
   {
      return nullptr;
   }

   const auto normalized = NormalizeAnimPath(sheetPath);
   if (const auto existing = sheets_.find(normalized); existing != sheets_.end())
   {
      return &existing->second;
   }

   const auto fullPath = IMAGES_DIR / normalized;
   if (!std::filesystem::exists(fullPath))
   {
      Logger::Warn("SpriteAnimationLibrary: sequence file '{}' not found", fullPath.string());
      return nullptr;
   }

   nlohmann::json json;
   try
   {
      json = FileManager::LoadJsonFile(fullPath.string());
   }
   catch (const std::exception& error)
   {
      Logger::Warn("SpriteAnimationLibrary: failed to parse '{}': {}", fullPath.string(),
                   error.what());
      return nullptr;
   }

   if (!json.is_object())
   {
      return nullptr;
   }

   const uint32_t columns = std::max(1U, ReadAnimUint(json, "columns", 1U));
   const uint32_t rows = std::max(1U, ReadAnimUint(json, "rows", 1U));
   glm::ivec2 cellSize = {256, 256};
   if (const auto cellIt = json.find("cell");
       cellIt != json.end() && cellIt->is_array() && cellIt->size() == 2
       && cellIt->at(0).is_number_integer() && cellIt->at(1).is_number_integer())
   {
      cellSize = {std::max(1, cellIt->at(0).get< int32_t >()),
                  std::max(1, cellIt->at(1).get< int32_t >())};
   }

   const auto sheetDir = std::filesystem::path(normalized).parent_path();
   SheetData sheetData;

   const auto charactersIt = json.find("characters");
   if (charactersIt == json.end() || !charactersIt->is_object())
   {
      return nullptr;
   }

   for (const auto& [characterName, charJson] : charactersIt->items())
   {
      if (!charJson.is_object())
      {
         continue;
      }

      SpriteAnimationSet set;
      set.sheetPath = normalized;
      set.characterName = characterName;
      set.columns = columns;
      set.rows = rows;
      set.cellSize = cellSize;

      const float rawMultiplier = ReadAnimNumber(charJson, "sizeMultiplier", 1.0f);
      set.sizeMultiplier = std::isfinite(rawMultiplier)
                              ? std::clamp(rawMultiplier, MIN_SIZE_MULTIPLIER, MAX_SIZE_MULTIPLIER)
                              : 1.0f;
      set.forwardAngleOffset = ParseForwardAngleOffset(ReadAnimString(charJson, "forward", "east"));

      if (const auto atlasesIt = charJson.find("atlases");
          atlasesIt != charJson.end() && atlasesIt->is_object())
      {
         set.albedoTexture =
            ResolveAtlasTexturePath(sheetDir, ReadAnimString(*atlasesIt, "Albedo"));
         set.normalTexture =
            ResolveAtlasTexturePath(sheetDir, ReadAnimString(*atlasesIt, "Normal"));
         set.heightTexture =
            ResolveAtlasTexturePath(sheetDir, ReadAnimString(*atlasesIt, "Height"));
      }

      if (const auto clipsIt = charJson.find("clips");
          clipsIt != charJson.end() && clipsIt->is_object())
      {
         for (const auto& [clipName, clipJson] : clipsIt->items())
         {
            if (!clipJson.is_object())
            {
               continue;
            }

            SpriteAnimationClip clip;
            clip.name = clipName;
            clip.startFrame = ReadAnimUint(clipJson, "start", 0U);
            clip.frameCount = std::max(1U, ReadAnimUint(clipJson, "count", 1U));
            const float rawFps = ReadAnimNumber(clipJson, "fps", 12.0f);
            clip.fps = (std::isfinite(rawFps) && rawFps > 0.0f) ? rawFps : 12.0f;
            clip.loop = ReadAnimBool(clipJson, "loop", true);
            set.clips.push_back(std::move(clip));
         }
      }

      std::ranges::sort(set.clips, [](const SpriteAnimationClip& lhs, const SpriteAnimationClip& rhs) {
         if (lhs.startFrame != rhs.startFrame)
         {
            return lhs.startFrame < rhs.startFrame;
         }
         return lhs.name < rhs.name;
      });

      if (!set.albedoTexture.empty() && !set.clips.empty())
      {
         sheetData.characterOrder.push_back(characterName);
         sheetData.characters.emplace(characterName, std::move(set));
      }
   }

   std::ranges::sort(sheetData.characterOrder);
   auto [insertedIt, _] = sheets_.emplace(normalized, std::move(sheetData));
   return &insertedIt->second;
}

const SpriteAnimationSet*
SpriteAnimationLibrary::GetAnimationSet(const std::string& sheetPath,
                                        const std::string& characterName)
{
   const auto* sheet = LoadSheet(sheetPath);
   if (sheet == nullptr)
   {
      return nullptr;
   }

   const auto it = sheet->characters.find(characterName);
   return it != sheet->characters.end() ? &it->second : nullptr;
}

const SpriteAnimationSet*
SpriteAnimationLibrary::FindAnimationSetForTexture(const std::string& textureName)
{
   if (textureName.empty())
   {
      return nullptr;
   }

   const std::filesystem::path texPath(textureName);
   std::string characterName = texPath.stem().string();
   constexpr std::string_view albedoSuffix = "_Albedo";
   if (characterName.ends_with(albedoSuffix))
   {
      characterName.resize(characterName.size() - albedoSuffix.size());
   }
   if (characterName.empty())
   {
      return nullptr;
   }

   const auto parent = texPath.parent_path();
   std::vector< std::string > candidateSheets;
   if (parent.filename() == "Albedo")
   {
      candidateSheets.push_back(
         NormalizeAnimPath((parent.parent_path() / "Animation" / "sequences.json").generic_string()));
   }
   candidateSheets.push_back(NormalizeAnimPath((parent / "sequences.json").generic_string()));
   candidateSheets.push_back(
      NormalizeAnimPath((parent / "Animation" / "sequences.json").generic_string()));

   for (const auto& candidate : candidateSheets)
   {
      if (std::filesystem::exists(IMAGES_DIR / candidate))
      {
         if (const auto* set = GetAnimationSet(candidate, characterName); set != nullptr)
         {
            return set;
         }
      }
   }

   return nullptr;
}

std::vector< std::string >
SpriteAnimationLibrary::GetCharactersInSheet(const std::string& sheetPath)
{
   const auto* sheet = LoadSheet(sheetPath);
   return sheet != nullptr ? sheet->characterOrder : std::vector< std::string >{};
}

const std::vector< std::string >&
SpriteAnimationLibrary::DiscoverAvailableSheets(bool forceRefresh)
{
   if (!forceRefresh && discoveredSheets_.has_value())
   {
      return *discoveredSheets_;
   }

   std::vector< std::string > sheets;
   std::error_code ec;
   if (std::filesystem::exists(IMAGES_DIR, ec))
   {
      for (const auto& entry : std::filesystem::recursive_directory_iterator(IMAGES_DIR, ec))
      {
         if (entry.is_regular_file(ec) && entry.path().filename() == "sequences.json")
         {
            const auto relPath = std::filesystem::relative(entry.path(), IMAGES_DIR, ec);
            if (!ec)
            {
               sheets.push_back(NormalizeAnimPath(relPath.generic_string()));
            }
         }
      }
      std::ranges::sort(sheets);
   }

   discoveredSheets_ = std::move(sheets);
   return *discoveredSheets_;
}

void
SpriteAnimationLibrary::Clear()
{
   sheets_.clear();
   discoveredSheets_.reset();
}

SpriteAnimator::SpriteAnimator(const SpriteAnimator& other)
   : config_(other.config_),
     animationSet_(other.animationSet_),
     currentState_(other.currentState_),
     statesQueue_(other.statesQueue_ ? std::make_unique< StateList< State > >(*other.statesQueue_)
                                     : nullptr)
{
}

SpriteAnimator&
SpriteAnimator::operator=(const SpriteAnimator& other)
{
   if (this != &other)
   {
      config_ = other.config_;
      animationSet_ = other.animationSet_;
      currentState_ = other.currentState_;
      statesQueue_ = other.statesQueue_
                        ? std::make_unique< StateList< State > >(*other.statesQueue_)
                        : nullptr;
   }
   return *this;
}

bool
SpriteAnimator::Configure(const SpriteAnimationConfig& config)
{
   config_ = SanitizeSpriteAnimationConfig(config);
   animationSet_ = nullptr;
   currentState_ = {};
   statesQueue_.reset();

   if (!config_.enabled || config_.sheetPath.empty() || config_.character.empty())
   {
      return false;
   }

   animationSet_ = SpriteAnimationLibrary::GetAnimationSet(config_.sheetPath, config_.character);
   if (animationSet_ == nullptr || animationSet_->clips.empty())
   {
      return false;
   }

   if (config_.clip.empty() || !animationSet_->FindClipIndex(config_.clip).has_value())
   {
      config_.clip = animationSet_->GetDefaultClipName();
   }

   const auto clipIndex = animationSet_->FindClipIndex(config_.clip).value_or(0U);
   currentState_.animationSet = animationSet_;
   currentState_.clipIndex = clipIndex;
   currentState_.elapsedSeconds = 0.0f;
   currentState_.currentFrameInClip = 0;
   currentState_.playing = config_.playing;
   currentState_.finished = false;
   statesQueue_ = std::make_unique< StateList< State > >();
   return true;
}

void
SpriteAnimator::Clear()
{
   config_ = {};
   animationSet_ = nullptr;
   currentState_ = {};
   statesQueue_.reset();
}

bool
SpriteAnimator::IsActive() const
{
   const auto* activeSet = GetAnimationSet();
   return config_.enabled && activeSet != nullptr && !activeSet->clips.empty();
}

const SpriteAnimationConfig&
SpriteAnimator::GetConfig() const
{
   return config_;
}

const SpriteAnimationSet*
SpriteAnimator::GetAnimationSet() const
{
   return currentState_.animationSet != nullptr ? currentState_.animationSet : animationSet_;
}

const SpriteAnimationSet*
SpriteAnimator::GetBaseAnimationSet() const
{
   return animationSet_;
}

bool
SpriteAnimator::SwitchAnimationSet(const std::string& sheetPath, const std::string& characterName,
                                   std::string_view preferredClip, bool restartIfSame)
{
   const auto* newSet = SpriteAnimationLibrary::GetAnimationSet(sheetPath, characterName);
   if (newSet == nullptr || newSet->clips.empty())
   {
      return false;
   }

   if (!config_.enabled)
   {
      config_.enabled = true;
      config_.sheetPath = newSet->sheetPath;
      config_.character = newSet->characterName;
      config_.clip = newSet->GetDefaultClipName();
      animationSet_ = newSet;
   }

   if (statesQueue_ == nullptr)
   {
      statesQueue_ = std::make_unique< StateList< State > >();
   }

   std::optional< size_t > clipIndex;
   if (!preferredClip.empty())
   {
      clipIndex = newSet->FindClipIndex(preferredClip);
   }
   if (!clipIndex.has_value())
   {
      if (const auto* currentClip = GetCurrentClip(); currentClip != nullptr)
      {
         clipIndex = newSet->FindClipIndex(currentClip->name);
      }
   }
   if (!clipIndex.has_value())
   {
      clipIndex = newSet->FindClipIndex(newSet->GetDefaultClipName());
   }
   const size_t resolvedClipIndex = clipIndex.value_or(0U);

   if (GetAnimationSet() == newSet && currentState_.clipIndex == resolvedClipIndex
       && !restartIfSame)
   {
      return true;
   }

   currentState_.animationSet = newSet;
   currentState_.clipIndex = resolvedClipIndex;
   currentState_.elapsedSeconds = 0.0f;
   currentState_.currentFrameInClip = 0;
   currentState_.finished = false;
   currentState_.playing = true;
   return true;
}

bool
SpriteAnimator::RestoreBaseAnimationSet(std::string_view preferredClip, bool restartIfSame)
{
   if (animationSet_ == nullptr)
   {
      return false;
   }

   return SwitchAnimationSet(animationSet_->sheetPath, animationSet_->characterName, preferredClip,
                             restartIfSame);
}

bool
SpriteAnimator::SetClip(std::string_view clipName, bool restartIfSame)
{
   const auto* activeSet = GetAnimationSet();
   if (!IsActive() || activeSet == nullptr)
   {
      return false;
   }

   const auto clipIndex = activeSet->FindClipIndex(clipName);
   if (!clipIndex.has_value())
   {
      return false;
   }

   if (*clipIndex == currentState_.clipIndex && !restartIfSame)
   {
      return true;
   }

   currentState_.clipIndex = *clipIndex;
   currentState_.elapsedSeconds = 0.0f;
   currentState_.currentFrameInClip = 0;
   currentState_.finished = false;
   currentState_.playing = true;
   return true;
}

void
SpriteAnimator::SetDefaultClip(std::string_view clipName)
{
   if (!IsActive())
   {
      return;
   }

   if (const auto clipIndex = animationSet_->FindClipIndex(clipName); clipIndex.has_value())
   {
      config_.clip = animationSet_->clips.at(*clipIndex).name;
      currentState_.clipIndex = *clipIndex;
      currentState_.elapsedSeconds = 0.0f;
      currentState_.currentFrameInClip = 0;
      currentState_.finished = false;
      currentState_.playing = config_.playing;
   }
}

void
SpriteAnimator::SetPlaying(bool playing)
{
   currentState_.playing = playing;
   if (playing && currentState_.finished)
   {
      RestartClip();
   }
}

void
SpriteAnimator::SetDefaultPlaying(bool playing)
{
   config_.playing = playing;
   SetPlaying(playing);
}

void
SpriteAnimator::SetSpeed(float speed)
{
   if (std::isfinite(speed))
   {
      config_.speed = std::clamp(speed, MIN_ANIMATION_SPEED, MAX_ANIMATION_SPEED);
   }
}

void
SpriteAnimator::SetFrameInClip(uint32_t frameInClip)
{
   const auto* clip = GetCurrentClip();
   if (clip == nullptr)
   {
      return;
   }

   const uint32_t maxFrame = clip->frameCount > 0U ? (clip->frameCount - 1U) : 0U;
   currentState_.currentFrameInClip = std::min(frameInClip, maxFrame);
   currentState_.elapsedSeconds =
      clip->fps > 0.0f ? (static_cast< float >(currentState_.currentFrameInClip) / clip->fps)
                       : 0.0f;
   currentState_.finished = !clip->loop && currentState_.currentFrameInClip == maxFrame;
}

void
SpriteAnimator::RestartClip()
{
   currentState_.elapsedSeconds = 0.0f;
   currentState_.currentFrameInClip = 0;
   currentState_.finished = false;
   currentState_.playing = true;
}

void
SpriteAnimator::AdvanceTime(time::milliseconds deltaTime)
{
   const auto* clip = GetCurrentClip();
   if (clip == nullptr || !currentState_.playing || currentState_.finished || config_.speed <= 0.0f
       || clip->frameCount <= 1U || clip->fps <= 0.0f)
   {
      return;
   }

   const float dtSeconds = static_cast< float >(deltaTime.count()) / 1000.0f;
   if (dtSeconds <= 0.0f)
   {
      return;
   }

   currentState_.elapsedSeconds += dtSeconds * config_.speed;
   const float totalDuration = static_cast< float >(clip->frameCount) / clip->fps;

   if (clip->loop)
   {
      if (totalDuration > 0.0f)
      {
         currentState_.elapsedSeconds = std::fmod(currentState_.elapsedSeconds, totalDuration);
      }
      const auto rawFrame =
         static_cast< uint32_t >(std::floor(currentState_.elapsedSeconds * clip->fps));
      currentState_.currentFrameInClip = rawFrame % clip->frameCount;
   }
   else
   {
      const float framePosition = currentState_.elapsedSeconds * clip->fps;
      if (framePosition >= static_cast< float >(clip->frameCount))
      {
         currentState_.currentFrameInClip = clip->frameCount - 1U;
         currentState_.elapsedSeconds = totalDuration;
         currentState_.finished = true;
      }
      else
      {
         currentState_.currentFrameInClip =
            std::min(static_cast< uint32_t >(std::floor(framePosition)), clip->frameCount - 1U);
      }
   }
}

void
SpriteAnimator::SaveState()
{
   if (!IsActive())
   {
      return;
   }

   if (statesQueue_ == nullptr)
   {
      statesQueue_ = std::make_unique< StateList< State > >();
   }

   statesQueue_->PushState(currentState_);
}

void
SpriteAnimator::RestoreState()
{
   if (!IsActive() || statesQueue_ == nullptr)
   {
      return;
   }

   if (statesQueue_->GetNumFrames() > 0)
   {
      currentState_ = statesQueue_->GetLastState();
   }
}

void
SpriteAnimator::Step(time::milliseconds deltaTime)
{
   if (!IsActive())
   {
      return;
   }

   AdvanceTime(deltaTime);
}

void
SpriteAnimator::Update(time::milliseconds deltaTime, bool isReverse)
{
   if (isReverse)
   {
      RestoreState();
      return;
   }

   SaveState();
   Step(deltaTime);
}

void
SpriteAnimator::UpdatePreview(time::milliseconds deltaTime)
{
   Step(deltaTime);
}

renderer::SpriteSheetFrame
SpriteAnimator::GetCurrentSheetFrame() const
{
   const auto* activeSet = GetAnimationSet();
   const auto* clip = GetCurrentClip();
   if (clip == nullptr || activeSet == nullptr)
   {
      return {};
   }

   return {
      .columns = activeSet->columns,
      .rows = activeSet->rows,
      .frameIndex = clip->startFrame + currentState_.currentFrameInClip,
   };
}

const SpriteAnimationClip*
SpriteAnimator::GetCurrentClip() const
{
   const auto* activeSet = GetAnimationSet();
   if (!IsActive() || activeSet == nullptr || currentState_.clipIndex >= activeSet->clips.size())
   {
      return nullptr;
   }
   return &activeSet->clips.at(currentState_.clipIndex);
}

uint32_t
SpriteAnimator::GetCurrentFrameInClip() const
{
   return currentState_.currentFrameInClip;
}

bool
SpriteAnimator::IsPlaying() const
{
   return currentState_.playing;
}

bool
SpriteAnimator::IsFinished() const
{
   return currentState_.finished;
}

float
SpriteAnimator::GetSizeMultiplier() const
{
   const auto* activeSet = GetAnimationSet();
   return (IsActive() && activeSet != nullptr) ? activeSet->sizeMultiplier : 1.0f;
}

float
SpriteAnimator::GetForwardAngleOffset() const
{
   const auto* activeSet = GetAnimationSet();
   return (IsActive() && activeSet != nullptr) ? activeSet->forwardAngleOffset : 0.0f;
}

} // namespace looper
