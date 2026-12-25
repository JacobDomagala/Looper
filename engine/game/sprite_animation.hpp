#pragma once

#include "renderer/types.hpp"
#include "state_list.hpp"
#include "utils/time/time_step.hpp"

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace looper {

struct SpriteAnimationClip
{
   std::string name;
   uint32_t startFrame = 0;
   uint32_t frameCount = 1;
   float fps = 12.0f;
   bool loop = true;
};

struct SpriteAnimationSet
{
   std::string sheetPath;
   std::string characterName;
   uint32_t columns = 1;
   uint32_t rows = 1;
   glm::ivec2 cellSize = {256, 256};
   float sizeMultiplier = 1.0f;
   // Angle of the authored sprite's forward direction in world radians (east = 0, north = +pi/2).
   float forwardAngleOffset = 0.0f;
   std::string albedoTexture;
   std::string normalTexture;
   std::string heightTexture;
   std::vector< SpriteAnimationClip > clips;

   [[nodiscard]] std::optional< size_t >
   FindClipIndex(std::string_view clipName) const;

   [[nodiscard]] const SpriteAnimationClip*
   GetClip(std::string_view clipName) const;

   [[nodiscard]] std::string
   GetDefaultClipName() const;
};

struct SpriteAnimationConfig
{
   bool enabled = false;
   std::string sheetPath;
   std::string character;
   std::string clip;
   float speed = 1.0f;
   bool playing = true;

   bool
   operator==(const SpriteAnimationConfig&) const = default;
};

[[nodiscard]] SpriteAnimationConfig
SanitizeSpriteAnimationConfig(SpriteAnimationConfig config);

[[nodiscard]] SpriteAnimationConfig
ReadSpriteAnimationConfig(const nlohmann::json& json);

[[nodiscard]] nlohmann::json
WriteSpriteAnimationConfig(const SpriteAnimationConfig& config);

[[nodiscard]] renderer::SpriteSheetFrame
SanitizeAtlasFrame(renderer::SpriteSheetFrame frame);

[[nodiscard]] renderer::SpriteSheetFrame
ReadAtlasFrame(const nlohmann::json& json);

[[nodiscard]] nlohmann::json
WriteAtlasFrame(const renderer::SpriteSheetFrame& frame);

class SpriteAnimationLibrary
{
 public:
   static const SpriteAnimationSet*
   GetAnimationSet(const std::string& sheetPath, const std::string& characterName);

   static const SpriteAnimationSet*
   FindAnimationSetForTexture(const std::string& textureName);

   static std::vector< std::string >
   GetCharactersInSheet(const std::string& sheetPath);

   static const std::vector< std::string >&
   DiscoverAvailableSheets(bool forceRefresh = false);

   static void
   Clear();

 private:
   struct SheetData
   {
      std::vector< std::string > characterOrder;
      std::unordered_map< std::string, SpriteAnimationSet > characters;
   };

   static const SheetData*
   LoadSheet(const std::string& sheetPath);

   static inline std::unordered_map< std::string, SheetData > sheets_ = {}; // NOLINT
   static inline std::optional< std::vector< std::string > > discoveredSheets_; // NOLINT
};

class SpriteAnimator
{
 public:
   SpriteAnimator() = default;
   SpriteAnimator(const SpriteAnimator& other);
   SpriteAnimator&
   operator=(const SpriteAnimator& other);
   SpriteAnimator(SpriteAnimator&&) noexcept = default;
   SpriteAnimator&
   operator=(SpriteAnimator&&) noexcept = default;
   ~SpriteAnimator() = default;

   bool
   Configure(const SpriteAnimationConfig& config);

   void
   Clear();

   [[nodiscard]] bool
   IsActive() const;

   [[nodiscard]] const SpriteAnimationConfig&
   GetConfig() const;

   [[nodiscard]] const SpriteAnimationSet*
   GetAnimationSet() const;

   [[nodiscard]] const SpriteAnimationSet*
   GetBaseAnimationSet() const;

   bool
   SwitchAnimationSet(const std::string& sheetPath, const std::string& characterName,
                      std::string_view preferredClip = {}, bool restartIfSame = false);

   bool
   RestoreBaseAnimationSet(std::string_view preferredClip = {}, bool restartIfSame = false);

   bool
   SetClip(std::string_view clipName, bool restartIfSame = false);

   void
   SetDefaultClip(std::string_view clipName);

   void
   SetPlaying(bool playing);

   void
   SetDefaultPlaying(bool playing);

   void
   SetSpeed(float speed);

   void
   SetFrameInClip(uint32_t frameInClip);

   void
   RestartClip();

   void
   SaveState();

   void
   RestoreState();

   void
   Step(time::milliseconds deltaTime);

   void
   Update(time::milliseconds deltaTime, bool isReverse);

   void
   UpdatePreview(time::milliseconds deltaTime);

   [[nodiscard]] renderer::SpriteSheetFrame
   GetCurrentSheetFrame() const;

   [[nodiscard]] const SpriteAnimationClip*
   GetCurrentClip() const;

   [[nodiscard]] uint32_t
   GetCurrentFrameInClip() const;

   [[nodiscard]] bool
   IsPlaying() const;

   [[nodiscard]] bool
   IsFinished() const;

   [[nodiscard]] float
   GetSizeMultiplier() const;

   [[nodiscard]] float
   GetForwardAngleOffset() const;

 private:
   void
   AdvanceTime(time::milliseconds deltaTime);

   struct State
   {
      const SpriteAnimationSet* animationSet = nullptr;
      size_t clipIndex = 0;
      float elapsedSeconds = 0.0f;
      uint32_t currentFrameInClip = 0;
      bool playing = true;
      bool finished = false;
   };

   SpriteAnimationConfig config_ = {};
   const SpriteAnimationSet* animationSet_ = nullptr;
   State currentState_ = {};
   std::unique_ptr< StateList< State > > statesQueue_;
};

} // namespace looper
