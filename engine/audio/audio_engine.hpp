#pragma once

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace looper::audio {

enum class AudioBus : std::uint8_t
{
   SFX = 0,
   Music,
   Ambient
};

[[nodiscard]] inline std::string_view
AudioBusToString(AudioBus bus)
{
   switch (bus)
   {
      case AudioBus::Music:
         return "Music";
      case AudioBus::Ambient:
         return "Ambient";
      case AudioBus::SFX:
      default:
         return "SFX";
   }
}

[[nodiscard]] inline AudioBus
AudioBusFromString(std::string_view value)
{
   if (value == "Music" || value == "music")
   {
      return AudioBus::Music;
   }
   if (value == "Ambient" || value == "ambient")
   {
      return AudioBus::Ambient;
   }
   return AudioBus::SFX;
}

struct AudioSettings
{
   float masterVolume = 1.0f;
   float sfxVolume = 1.0f;
   float musicVolume = 0.7f;
   float ambientVolume = 0.8f;
   bool muted = false;
};

[[nodiscard]] inline AudioSettings
SanitizeAudioSettings(AudioSettings settings)
{
   const auto clampVol = [](float v, float fallback) {
      return std::isfinite(v) ? std::clamp(v, 0.0f, 2.0f) : fallback;
   };
   settings.masterVolume = clampVol(settings.masterVolume, 1.0f);
   settings.sfxVolume = clampVol(settings.sfxVolume, 1.0f);
   settings.musicVolume = clampVol(settings.musicVolume, 0.7f);
   settings.ambientVolume = clampVol(settings.ambientVolume, 0.8f);
   return settings;
}

struct SpatialAudioMix
{
   float gain = 0.0f;
   float pan = 0.0f; // -1.0 (full left) .. 0.0 (center) .. +1.0 (full right)
};

// Deterministic 2D distance attenuation & stereo panning for point sound emitters.
[[nodiscard]] SpatialAudioMix
ComputePointSpatialMix(const glm::vec2& emitterPos, const glm::vec2& listenerPos,
                       float minDistance, float maxDistance, float rolloff, bool spatial);

// Resolves a clip path relative to AUDIO_DIR (or accepts an existing absolute path).
// Returns an empty path if the file does not exist.
[[nodiscard]] std::filesystem::path
ResolveAudioClipPath(std::string_view clipPath);

// Scans assets/audio recursively for supported audio files (.wav, .mp3, .flac, .ogg).
[[nodiscard]] const std::vector< std::string >&
DiscoverAvailableAudioClips(bool forceRefresh = false);

struct OneShotParams
{
   AudioBus bus = AudioBus::SFX;
   float volume = 1.0f;
   float pitch = 1.0f;
   float pitchJitter = 0.0f;
   float minDistance = 96.0f;
   float maxDistance = 1200.0f;
   float rolloff = 1.0f;
   bool spatial = true;
};

class AudioEngine
{
 public:
   static constexpr size_t MAX_ONE_SHOT_VOICES = 48U;

   static void
   Initialize(const AudioSettings& settings = {});

   static void
   Shutdown();

   [[nodiscard]] static bool
   IsInitialized();

   [[nodiscard]] static bool
   HasAudioDevice();

   static void
   ApplySettings(const AudioSettings& settings);

   [[nodiscard]] static AudioSettings
   GetSettings();

   static void
   SetListenerPosition(const glm::vec2& position);

   [[nodiscard]] static glm::vec2
   GetListenerPosition();

   static void
   Update(float dtSeconds);

   static void
   PlayOneShot(std::string_view clipPath, const glm::vec2& worldPosition,
               const OneShotParams& params = {});

   static void
   StopAllOneShots();

   // Monotonic generation counter incremented on Shutdown so SoundVoiceSlot instances never
   // touch a torn-down ma_engine.
   [[nodiscard]] static uint64_t
   GetEngineGeneration();

 private:
   friend class SoundVoiceSlot;
};

// RAII handle for a continuous or regional sound voice (analogous to renderer::LightRenderSlot).
// Copies start unallocated; moves transfer ownership; destruction stops & frees cleanly.
class SoundVoiceSlot
{
 public:
   SoundVoiceSlot();
   ~SoundVoiceSlot();

   SoundVoiceSlot(const SoundVoiceSlot& other);
   SoundVoiceSlot&
   operator=(const SoundVoiceSlot& other);

   SoundVoiceSlot(SoundVoiceSlot&& other) noexcept;
   SoundVoiceSlot&
   operator=(SoundVoiceSlot&& other) noexcept;

   void
   Sync(std::string_view clipPath, AudioBus bus, float targetGain, float pan, float pitch,
        bool loop, float fadeTimeSeconds, float dtSeconds, bool shouldPlay);

   void
   Release();

   [[nodiscard]] bool
   IsPlaying() const;

   [[nodiscard]] float
   GetCurrentGain() const
   {
      return currentGain_;
   }

 private:
   struct Impl;
   std::unique_ptr< Impl > impl_;
   uint64_t engineGeneration_ = 0U;
   std::string loadedClip_;
   AudioBus loadedBus_ = AudioBus::SFX;
   bool loadedLoop_ = true;
   float currentGain_ = 0.0f;
};

} // namespace looper::audio
