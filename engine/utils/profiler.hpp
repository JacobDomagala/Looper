#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace looper {

enum class ProfileCategory : uint8_t
{
   General = 0,
   Simulation = 1,
   Render = 2,
   UI = 3,
   IO = 4,
   Sync = 5,
   GPU = 6,
};

struct CpuProfileEvent
{
   const char* name = nullptr;
   uint64_t startNs = 0;
   uint64_t durationNs = 0;
   uint16_t depth = 0;
   ProfileCategory category = ProfileCategory::General;
};

struct GpuProfileEvent
{
   const char* name = nullptr;
   uint64_t startNs = 0;
   uint64_t durationNs = 0;
   uint16_t depth = 0;
};

struct ThreadProfileTrack
{
   uint64_t threadId = 0;
   std::string threadName;
   std::vector< CpuProfileEvent > events;
};

struct ProfileFrameMetrics
{
   uint64_t frameIndex = 0;
   uint64_t frameStartNs = 0;
   uint64_t cpuFrameTotalNs = 0;
   uint64_t cpuActiveNs = 0;
   uint64_t syncWaitNs = 0;
   uint64_t gpuTotalNs = 0;
   uint64_t gpuRadianceNs = 0;
   uint64_t gpuMainPassNs = 0;
};

struct ScopeAggregateStat
{
   const char* name = nullptr;
   std::string threadName;
   ProfileCategory category = ProfileCategory::General;
   uint32_t calls = 0;
   double lastMs = 0.0;
   double avgMs = 0.0;
   double maxMs = 0.0;
};

struct ProfileFrameSnapshot
{
   ProfileFrameMetrics metrics = {};
   std::vector< ThreadProfileTrack > cpuTracks;
   std::vector< GpuProfileEvent > gpuEvents;
   std::vector< ScopeAggregateStat > cpuStats;
   std::vector< ScopeAggregateStat > gpuStats;
};

class Profiler
{
 public:
   static constexpr size_t MAX_EVENTS_PER_THREAD = 512U;
   static constexpr size_t HISTORY_FRAMES = 180U;

   static void
   SetEnabled(bool enabled);

   [[nodiscard]] static bool
   IsEnabled();

   static void
   SetPaused(bool paused);

   [[nodiscard]] static bool
   IsPaused();

   static void
   SetThreadName(std::string_view name);

   static void
   SetGpuInfo(std::string_view gpuName, std::string_view presentMode);

   [[nodiscard]] static std::string
   GetGpuName();

   [[nodiscard]] static std::string
   GetPresentModeName();

   static void
   BeginFrame();

   static void
   EndFrame();

   static void
   SubmitGpuEvents(std::vector< GpuProfileEvent >&& events);

   [[nodiscard]] static uint64_t
   NowNs();

   static void
   RecordCpuEvent(const char* name, uint64_t startNs, uint64_t durationNs, uint16_t depth,
                  ProfileCategory category);

   [[nodiscard]] static ProfileFrameSnapshot
   GetLatestSnapshot();

   [[nodiscard]] static std::vector< ProfileFrameMetrics >
   GetFrameHistory();

   static void
   ResetStats();

   // Clears all accumulated scopes, GPU events, history, and latest snapshot (e.g., when
   // transitioning between Editor and Game sessions so each measures only its own loop).
   static void
   ResetSession();

   static bool
   ExportChromeTrace(const std::string& filePath);

   class ScopedCpuZone
   {
    public:
      explicit ScopedCpuZone(const char* name, ProfileCategory category = ProfileCategory::General);
      ~ScopedCpuZone();

      ScopedCpuZone(const ScopedCpuZone&) = delete;
      ScopedCpuZone&
      operator=(const ScopedCpuZone&) = delete;
      ScopedCpuZone(ScopedCpuZone&&) = delete;
      ScopedCpuZone&
      operator=(ScopedCpuZone&&) = delete;

    private:
      const char* name_ = nullptr;
      uint64_t startNs_ = 0;
      uint16_t depth_ = 0;
      ProfileCategory category_ = ProfileCategory::General;
      bool active_ = false;
   };

 private:
   struct ThreadBuffer
   {
      uint64_t threadId = 0;
      std::string name;
      std::mutex mutex;
      std::array< CpuProfileEvent, MAX_EVENTS_PER_THREAD > events;
      uint32_t count = 0;
      std::atomic< bool > alive = true;
      uint32_t idleFrames = 0;
   };

   struct ThreadSlotGuard
   {
      std::shared_ptr< ThreadBuffer > buffer;
      uint16_t depth = 0;

      ThreadSlotGuard() = default;
      ~ThreadSlotGuard();
      ThreadSlotGuard(const ThreadSlotGuard&) = delete;
      ThreadSlotGuard&
      operator=(const ThreadSlotGuard&) = delete;
      ThreadSlotGuard(ThreadSlotGuard&&) = delete;
      ThreadSlotGuard&
      operator=(ThreadSlotGuard&&) = delete;
   };

   static ThreadSlotGuard&
   GetThreadSlot();
};

} // namespace looper

// NOLINTBEGIN(cppcoreguidelines-macro-usage)
#define LOOPER_PROFILE_CONCAT_IMPL(a, b) a##b
#define LOOPER_PROFILE_CONCAT(a, b) LOOPER_PROFILE_CONCAT_IMPL(a, b)
#define LOOPER_PROFILE_SCOPE(name) \
   const ::looper::Profiler::ScopedCpuZone LOOPER_PROFILE_CONCAT(looperProfileZone_, __LINE__)(name)
#define LOOPER_PROFILE_SCOPE_CAT(name, category)                                               \
   const ::looper::Profiler::ScopedCpuZone LOOPER_PROFILE_CONCAT(looperProfileZone_, __LINE__)( \
      name, category)
// NOLINTEND(cppcoreguidelines-macro-usage)
