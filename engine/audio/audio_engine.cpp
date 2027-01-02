#include "audio_engine.hpp"
#include "logger/logger.hpp"
#include "utils/file_manager.hpp"

#include <miniaudio.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <memory>
#include <random>
#include <utility>
#include <vector>

namespace looper::audio {
namespace {

struct OneShotVoice
{
   std::unique_ptr< ma_sound > sound;
};

struct EngineRuntime
{
   bool initialized = false;
   bool hasDevice = false;
   uint64_t generation = 0U;
   AudioSettings settings = {};
   glm::vec2 listenerPos = {0.0f, 0.0f};

   ma_engine engine = {};
   ma_sound_group sfxGroup = {};
   ma_sound_group musicGroup = {};
   ma_sound_group ambientGroup = {};
   bool groupsInitialized = false;

   std::vector< OneShotVoice > oneShots;
   std::mt19937 rng{std::random_device{}()};
};

EngineRuntime&
GetRuntime()
{
   // NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
   static EngineRuntime runtime;
   return runtime;
}

ma_sound_group*
GetGroupForBus(EngineRuntime& rt, AudioBus bus)
{
   if (!rt.groupsInitialized)
   {
      return nullptr;
   }
   switch (bus)
   {
      case AudioBus::Music:
         return &rt.musicGroup;
      case AudioBus::Ambient:
         return &rt.ambientGroup;
      case AudioBus::SFX:
      default:
         return &rt.sfxGroup;
   }
}

void
ApplyGroupVolumes(EngineRuntime& rt)
{
   if (!rt.initialized || !rt.hasDevice)
   {
      return;
   }
   const float master = rt.settings.muted ? 0.0f : rt.settings.masterVolume;
   ma_engine_set_volume(&rt.engine, master);
   if (rt.groupsInitialized)
   {
      ma_sound_group_set_volume(&rt.sfxGroup, rt.settings.sfxVolume);
      ma_sound_group_set_volume(&rt.musicGroup, rt.settings.musicVolume);
      ma_sound_group_set_volume(&rt.ambientGroup, rt.settings.ambientVolume);
   }
}

[[nodiscard]] bool
IsSupportedAudioExtension(const std::filesystem::path& path)
{
   auto ext = path.extension().string();
   std::ranges::transform(ext, ext.begin(),
                          [](unsigned char c) { return static_cast< char >(std::tolower(c)); });
   return ext == ".wav" || ext == ".mp3" || ext == ".flac" || ext == ".ogg";
}

} // namespace

SpatialAudioMix
ComputePointSpatialMix(const glm::vec2& emitterPos, const glm::vec2& listenerPos,
                       float minDistance, float maxDistance, float rolloff, bool spatial)
{
   if (!spatial)
   {
      return {.gain = 1.0f, .pan = 0.0f};
   }

   const float safeMin = std::isfinite(minDistance) ? std::max(minDistance, 1.0f) : 96.0f;
   const float safeMax =
      std::isfinite(maxDistance) ? std::max(maxDistance, safeMin + 1.0f) : (safeMin + 900.0f);
   const float safeRolloff =
      std::isfinite(rolloff) ? std::clamp(rolloff, 0.1f, 8.0f) : 1.0f;

   const glm::vec2 delta = emitterPos - listenerPos;
   const float distance = glm::length(delta);
   if (distance >= safeMax)
   {
      return {.gain = 0.0f, .pan = 0.0f};
   }

   float gain = 1.0f;
   if (distance > safeMin)
   {
      const float normalized =
         std::clamp((distance - safeMin) / (safeMax - safeMin), 0.0f, 1.0f);
      gain = std::pow(1.0f - normalized, safeRolloff);
   }

   // Gentle stereo panning that reaches full L/R near 75% of maxDistance without harsh flips near center.
   const float panScale = std::max(safeMax * 0.75f, safeMin);
   const float pan = std::clamp(delta.x / panScale, -0.85f, 0.85f);
   return {.gain = gain, .pan = pan};
}

std::filesystem::path
ResolveAudioClipPath(std::string_view clipPath)
{
   if (clipPath.empty())
   {
      return {};
   }

   std::error_code ec;
   const std::filesystem::path candidate(clipPath);
   if (candidate.is_absolute())
   {
      return std::filesystem::is_regular_file(candidate, ec) ? candidate : std::filesystem::path{};
   }

   auto inAudioDir = AUDIO_DIR / candidate;
   if (std::filesystem::is_regular_file(inAudioDir, ec))
   {
      return inAudioDir;
   }

   auto inAssetsDir = ASSETS_DIR / candidate;
   if (std::filesystem::is_regular_file(inAssetsDir, ec))
   {
      return inAssetsDir;
   }

   return {};
}

const std::vector< std::string >&
DiscoverAvailableAudioClips(bool forceRefresh)
{
   // NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
   static std::vector< std::string > cached;
   // NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
   static bool populated = false;

   if (populated && !forceRefresh)
   {
      return cached;
   }

   cached.clear();
   populated = true;

   std::error_code ec;
   if (!std::filesystem::exists(AUDIO_DIR, ec) || !std::filesystem::is_directory(AUDIO_DIR, ec))
   {
      return cached;
   }

   for (const auto& entry : std::filesystem::recursive_directory_iterator(AUDIO_DIR, ec))
   {
      if (ec)
      {
         break;
      }
      if (!entry.is_regular_file(ec))
      {
         continue;
      }
      if (IsSupportedAudioExtension(entry.path()))
      {
         const auto rel = std::filesystem::relative(entry.path(), AUDIO_DIR, ec);
         if (!ec && !rel.empty())
         {
            cached.push_back(rel.generic_string());
         }
      }
   }

   std::ranges::sort(cached);
   return cached;
}

void
AudioEngine::Initialize(const AudioSettings& settings)
{
   auto& rt = GetRuntime();
   rt.settings = SanitizeAudioSettings(settings);
   if (rt.initialized)
   {
      ApplyGroupVolumes(rt);
      return;
   }

   ma_engine_config config = ma_engine_config_init();
   config.listenerCount = 1;

   const ma_result result = ma_engine_init(&config, &rt.engine);
   ++rt.generation;
   rt.initialized = true;

   if (result != MA_SUCCESS)
   {
      rt.hasDevice = false;
      rt.groupsInitialized = false;
      Logger::Warn("AudioEngine: Audio device unavailable (code {}). Running in silent mode.",
                   static_cast< int >(result));
      return;
   }

   rt.hasDevice = true;
   const bool sfxOk = ma_sound_group_init(&rt.engine, 0, nullptr, &rt.sfxGroup) == MA_SUCCESS;
   const bool musicOk = ma_sound_group_init(&rt.engine, 0, nullptr, &rt.musicGroup) == MA_SUCCESS;
   const bool ambientOk =
      ma_sound_group_init(&rt.engine, 0, nullptr, &rt.ambientGroup) == MA_SUCCESS;

   if (sfxOk && musicOk && ambientOk)
   {
      rt.groupsInitialized = true;
   }
   else
   {
      if (sfxOk)
      {
         ma_sound_group_uninit(&rt.sfxGroup);
      }
      if (musicOk)
      {
         ma_sound_group_uninit(&rt.musicGroup);
      }
      if (ambientOk)
      {
         ma_sound_group_uninit(&rt.ambientGroup);
      }
      rt.groupsInitialized = false;
   }

   ApplyGroupVolumes(rt);
   Logger::Info("AudioEngine: Initialized ({} Hz, {} ch).",
                ma_engine_get_sample_rate(&rt.engine), ma_engine_get_channels(&rt.engine));
}

void
AudioEngine::Shutdown()
{
   auto& rt = GetRuntime();
   if (!rt.initialized)
   {
      return;
   }

   StopAllOneShots();
   ++rt.generation;

   if (rt.hasDevice)
   {
      if (rt.groupsInitialized)
      {
         ma_sound_group_uninit(&rt.sfxGroup);
         ma_sound_group_uninit(&rt.musicGroup);
         ma_sound_group_uninit(&rt.ambientGroup);
         rt.groupsInitialized = false;
      }
      ma_engine_uninit(&rt.engine);
      rt.hasDevice = false;
   }

   rt.initialized = false;
}

bool
AudioEngine::IsInitialized()
{
   return GetRuntime().initialized;
}

bool
AudioEngine::HasAudioDevice()
{
   const auto& rt = GetRuntime();
   return rt.initialized && rt.hasDevice;
}

void
AudioEngine::ApplySettings(const AudioSettings& settings)
{
   auto& rt = GetRuntime();
   rt.settings = SanitizeAudioSettings(settings);
   ApplyGroupVolumes(rt);
}

AudioSettings
AudioEngine::GetSettings()
{
   return GetRuntime().settings;
}

void
AudioEngine::SetListenerPosition(const glm::vec2& position)
{
   GetRuntime().listenerPos = position;
}

glm::vec2
AudioEngine::GetListenerPosition()
{
   return GetRuntime().listenerPos;
}

void
AudioEngine::Update([[maybe_unused]] float dtSeconds)
{
   auto& rt = GetRuntime();
   if (!rt.initialized || !rt.hasDevice || rt.oneShots.empty())
   {
      return;
   }

   std::erase_if(rt.oneShots, [](OneShotVoice& voice) {
      if (!voice.sound)
      {
         return true;
      }
      if (ma_sound_at_end(voice.sound.get()) == MA_TRUE
          || ma_sound_is_playing(voice.sound.get()) == MA_FALSE)
      {
         ma_sound_uninit(voice.sound.get());
         voice.sound.reset();
         return true;
      }
      return false;
   });
}

void
AudioEngine::PlayOneShot(std::string_view clipPath, const glm::vec2& worldPosition,
                         const OneShotParams& params)
{
   auto& rt = GetRuntime();
   if (!rt.initialized || !rt.hasDevice || rt.settings.muted)
   {
      return;
   }

   const auto resolved = ResolveAudioClipPath(clipPath);
   if (resolved.empty())
   {
      return;
   }

   const auto mix = ComputePointSpatialMix(worldPosition, rt.listenerPos, params.minDistance,
                                           params.maxDistance, params.rolloff, params.spatial);
   const float finalVolume = std::clamp(params.volume, 0.0f, 2.0f) * mix.gain;
   if (finalVolume <= 0.001f)
   {
      return;
   }

   // Clean finished voices first, and evict oldest if at polyphony cap.
   Update(0.0f);
   if (rt.oneShots.size() >= MAX_ONE_SHOT_VOICES)
   {
      if (rt.oneShots.front().sound)
      {
         ma_sound_stop(rt.oneShots.front().sound.get());
         ma_sound_uninit(rt.oneShots.front().sound.get());
      }
      rt.oneShots.erase(rt.oneShots.begin());
   }

   auto sound = std::make_unique< ma_sound >();
   const auto pathStr = resolved.string();
   auto* group = GetGroupForBus(rt, params.bus);
   constexpr ma_uint32 flags = MA_SOUND_FLAG_DECODE | MA_SOUND_FLAG_NO_SPATIALIZATION;
   if (ma_sound_init_from_file(&rt.engine, pathStr.c_str(), flags, group, nullptr, sound.get())
       != MA_SUCCESS)
   {
      return;
   }

   float pitch = std::isfinite(params.pitch) ? std::clamp(params.pitch, 0.25f, 4.0f) : 1.0f;
   if (std::isfinite(params.pitchJitter) && params.pitchJitter > 1e-4f)
   {
      std::uniform_real_distribution< float > dist(-params.pitchJitter, params.pitchJitter);
      pitch = std::clamp(pitch + dist(rt.rng), 0.25f, 4.0f);
   }

   ma_sound_set_volume(sound.get(), finalVolume);
   ma_sound_set_pan(sound.get(), mix.pan);
   ma_sound_set_pitch(sound.get(), pitch);
   ma_sound_set_looping(sound.get(), MA_FALSE);
   ma_sound_start(sound.get());

   rt.oneShots.push_back(OneShotVoice{.sound = std::move(sound)});
}

void
AudioEngine::StopAllOneShots()
{
   auto& rt = GetRuntime();
   for (const auto& voice : rt.oneShots)
   {
      if (voice.sound)
      {
         ma_sound_stop(voice.sound.get());
         ma_sound_uninit(voice.sound.get());
      }
   }
   rt.oneShots.clear();
}

uint64_t
AudioEngine::GetEngineGeneration()
{
   return GetRuntime().generation;
}

struct SoundVoiceSlot::Impl
{
   ma_sound sound = {};
   bool initialized = false;
};

SoundVoiceSlot::SoundVoiceSlot() = default;

SoundVoiceSlot::~SoundVoiceSlot()
{
   Release();
}

SoundVoiceSlot::SoundVoiceSlot([[maybe_unused]] const SoundVoiceSlot& other) : SoundVoiceSlot()
{
}

SoundVoiceSlot&
SoundVoiceSlot::operator=(const SoundVoiceSlot& other)
{
   if (this != &other)
   {
      Release();
      engineGeneration_ = 0U;
      loadedClip_.clear();
      loadedBus_ = AudioBus::SFX;
      loadedLoop_ = true;
      currentGain_ = 0.0f;
   }
   return *this;
}

SoundVoiceSlot::SoundVoiceSlot(SoundVoiceSlot&& other) noexcept
   : impl_(std::move(other.impl_)),
     engineGeneration_(std::exchange(other.engineGeneration_, 0U)),
     loadedClip_(std::move(other.loadedClip_)),
     loadedBus_(other.loadedBus_),
     loadedLoop_(other.loadedLoop_),
     currentGain_(std::exchange(other.currentGain_, 0.0f))
{
}

SoundVoiceSlot&
SoundVoiceSlot::operator=(SoundVoiceSlot&& other) noexcept
{
   if (this != &other)
   {
      Release();
      impl_ = std::move(other.impl_);
      engineGeneration_ = std::exchange(other.engineGeneration_, 0U);
      loadedClip_ = std::move(other.loadedClip_);
      loadedBus_ = other.loadedBus_;
      loadedLoop_ = other.loadedLoop_;
      currentGain_ = std::exchange(other.currentGain_, 0.0f);
   }
   return *this;
}

void
SoundVoiceSlot::Sync(std::string_view clipPath, AudioBus bus, float targetGain, float pan,
                     float pitch, bool loop, float fadeTimeSeconds, float dtSeconds,
                     bool shouldPlay)
{
   const float safeTarget =
      (shouldPlay && std::isfinite(targetGain)) ? std::clamp(targetGain, 0.0f, 2.0f) : 0.0f;
   const float safeDt = std::isfinite(dtSeconds) ? std::max(dtSeconds, 0.0f) : 0.0f;
   const float safeFade = std::isfinite(fadeTimeSeconds) ? std::max(fadeTimeSeconds, 0.0f) : 0.0f;

   if (safeFade <= 1e-4f || safeDt <= 0.0f)
   {
      currentGain_ = safeTarget;
   }
   else
   {
      const float maxStep = safeDt / safeFade;
      if (currentGain_ < safeTarget)
      {
         currentGain_ = std::min(safeTarget, currentGain_ + maxStep);
      }
      else if (currentGain_ > safeTarget)
      {
         currentGain_ = std::max(safeTarget, currentGain_ - maxStep);
      }
   }

   auto& rt = GetRuntime();
   if (!rt.initialized || !rt.hasDevice || clipPath.empty())
   {
      Release();
      return;
   }

   if (impl_ && impl_->initialized && engineGeneration_ != rt.generation)
   {
      // Engine was torn down & recreated; drop stale handle without calling ma_sound_uninit on freed engine.
      impl_->initialized = false;
      impl_.reset();
   }

   if (currentGain_ <= 0.001f && safeTarget <= 0.001f)
   {
      Release();
      return;
   }

   const bool needsReload = !impl_ || !impl_->initialized || loadedClip_ != clipPath
                            || loadedBus_ != bus || loadedLoop_ != loop;
   if (needsReload)
   {
      Release();
      const auto resolved = ResolveAudioClipPath(clipPath);
      if (resolved.empty())
      {
         return;
      }

      auto nextImpl = std::make_unique< Impl >();
      const auto pathStr = resolved.string();
      auto* group = GetGroupForBus(rt, bus);
      ma_uint32 flags = MA_SOUND_FLAG_NO_SPATIALIZATION;
      if (bus == AudioBus::Music)
      {
         flags |= MA_SOUND_FLAG_STREAM;
      }
      else
      {
         flags |= MA_SOUND_FLAG_DECODE;
      }

      if (ma_sound_init_from_file(&rt.engine, pathStr.c_str(), flags, group, nullptr,
                                  &nextImpl->sound)
          != MA_SUCCESS)
      {
         return;
      }

      nextImpl->initialized = true;
      ma_sound_set_looping(&nextImpl->sound, loop ? MA_TRUE : MA_FALSE);
      ma_sound_set_volume(&nextImpl->sound, currentGain_);
      ma_sound_set_pan(&nextImpl->sound, std::clamp(pan, -1.0f, 1.0f));
      ma_sound_set_pitch(&nextImpl->sound, std::clamp(pitch, 0.25f, 4.0f));
      ma_sound_start(&nextImpl->sound);

      impl_ = std::move(nextImpl);
      engineGeneration_ = rt.generation;
      loadedClip_ = std::string(clipPath);
      loadedBus_ = bus;
      loadedLoop_ = loop;
      return;
   }

   ma_sound_set_volume(&impl_->sound, currentGain_);
   ma_sound_set_pan(&impl_->sound, std::clamp(pan, -1.0f, 1.0f));
   ma_sound_set_pitch(&impl_->sound, std::clamp(pitch, 0.25f, 4.0f));
   if (loop && ma_sound_is_playing(&impl_->sound) == MA_FALSE)
   {
      ma_sound_start(&impl_->sound);
   }
}

void
SoundVoiceSlot::Release()
{
   if (impl_ && impl_->initialized)
   {
      const auto& rt = GetRuntime();
      if (rt.initialized && rt.hasDevice && engineGeneration_ == rt.generation)
      {
         ma_sound_stop(&impl_->sound);
         ma_sound_uninit(&impl_->sound);
      }
      impl_->initialized = false;
   }
   impl_.reset();
   loadedClip_.clear();
   engineGeneration_ = 0U;
}

bool
SoundVoiceSlot::IsPlaying() const
{
   if (!impl_ || !impl_->initialized)
   {
      return false;
   }
   const auto& rt = GetRuntime();
   if (!rt.initialized || !rt.hasDevice || engineGeneration_ != rt.generation)
   {
      return false;
   }
   return ma_sound_is_playing(&impl_->sound) == MA_TRUE;
}

} // namespace looper::audio
