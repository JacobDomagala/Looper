#include "profiler.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <string_view>
#include <thread>

namespace looper {
namespace {

constexpr double NS_TO_MS = 1e-6;
constexpr double EMA_ALPHA = 0.1;

struct ProfilerAggregateEntry
{
   std::string threadName;
   const char* name = nullptr;
   double avgMs = 0.0;
   double maxMs = 0.0;
};

struct ProfilerGlobalState
{
   std::atomic< bool > enabled = true;
   std::atomic< bool > paused = false;
   std::atomic< uint64_t > nextThreadId = 1;

   std::mutex registryMutex;
   std::vector< std::shared_ptr< void > > threadBuffers;

   std::mutex snapshotMutex;
   uint64_t frameCounter = 0;
   uint64_t currentFrameStartNs = 0;
   bool frameActive = false;

   std::vector< GpuProfileEvent > pendingGpuEvents;
   ProfileFrameSnapshot latestSnapshot;

   std::array< ProfileFrameMetrics, Profiler::HISTORY_FRAMES > history;
   size_t historyWriteIdx = 0;
   size_t historyCount = 0;

   std::vector< ProfilerAggregateEntry > cpuAggregates;
   std::vector< ProfilerAggregateEntry > gpuAggregates;

   std::string gpuName = "Unknown GPU";
   std::string presentModeName = "Unknown";
};

bool
NamesEqual(const char* lhs, const char* rhs)
{
   return lhs == rhs || (lhs != nullptr && rhs != nullptr && std::strcmp(lhs, rhs) == 0);
}

ProfilerAggregateEntry&
FindOrAddAggregate(std::vector< ProfilerAggregateEntry >& entries, std::string_view threadName,
                   const char* name)
{
   if (const auto it = std::ranges::find_if(
          entries, [&](const ProfilerAggregateEntry& entry) {
             return NamesEqual(entry.name, name) && entry.threadName == threadName;
          });
       it != entries.end())
   {
      return *it;
   }
   return entries.emplace_back(
      ProfilerAggregateEntry{.threadName = std::string(threadName), .name = name});
}

ProfilerGlobalState&
GetProfilerState()
{
   static ProfilerGlobalState state;
   return state;
}

uint64_t
ComputeMergedDurationNs(std::vector< std::pair< uint64_t, uint64_t > > intervals)
{
   if (intervals.empty())
   {
      return 0;
   }

   std::ranges::sort(intervals, [](const auto& lhs, const auto& rhs) {
      return lhs.first < rhs.first;
   });

   uint64_t total = 0;
   uint64_t curStart = intervals.front().first;
   uint64_t curEnd = intervals.front().second;
   for (size_t i = 1; i < intervals.size(); ++i)
   {
      const auto [start, end] = intervals.at(i);
      if (start <= curEnd)
      {
         curEnd = std::max(curEnd, end);
      }
      else
      {
         total += (curEnd - curStart);
         curStart = start;
         curEnd = end;
      }
   }
   total += (curEnd - curStart);
   return total;
}

} // namespace

Profiler::ThreadSlotGuard::~ThreadSlotGuard()
{
   if (buffer != nullptr)
   {
      buffer->alive.store(false, std::memory_order_relaxed);
   }
}

Profiler::ThreadSlotGuard&
Profiler::GetThreadSlot()
{
   static thread_local ThreadSlotGuard slot;
   if (slot.buffer == nullptr)
   {
      auto& state = GetProfilerState();
      auto buf = std::make_shared< ThreadBuffer >();
      buf->threadId = state.nextThreadId.fetch_add(1, std::memory_order_relaxed);
      buf->name = "Thread-" + std::to_string(buf->threadId);
      {
         const std::scoped_lock lock(state.registryMutex);
         state.threadBuffers.push_back(buf);
      }
      slot.buffer = std::move(buf);
   }
   return slot;
}

uint64_t
Profiler::NowNs()
{
   const auto now = std::chrono::steady_clock::now().time_since_epoch();
   return static_cast< uint64_t >(
      std::chrono::duration_cast< std::chrono::nanoseconds >(now).count());
}

void
Profiler::SetEnabled(bool enabled)
{
   GetProfilerState().enabled.store(enabled, std::memory_order_relaxed);
}

bool
Profiler::IsEnabled()
{
   return GetProfilerState().enabled.load(std::memory_order_relaxed);
}

void
Profiler::SetPaused(bool paused)
{
   GetProfilerState().paused.store(paused, std::memory_order_relaxed);
}

bool
Profiler::IsPaused()
{
   return GetProfilerState().paused.load(std::memory_order_relaxed);
}

void
Profiler::SetThreadName(std::string_view name)
{
   const auto& slot = GetThreadSlot();
   const std::scoped_lock lock(slot.buffer->mutex);
   slot.buffer->name = std::string(name);
}

void
Profiler::SetGpuInfo(std::string_view gpuName, std::string_view presentMode)
{
   auto& state = GetProfilerState();
   const std::scoped_lock lock(state.snapshotMutex);
   if (!gpuName.empty())
   {
      state.gpuName = std::string(gpuName);
   }
   if (!presentMode.empty())
   {
      state.presentModeName = std::string(presentMode);
   }
}

std::string
Profiler::GetGpuName()
{
   auto& state = GetProfilerState();
   const std::scoped_lock lock(state.snapshotMutex);
   return state.gpuName;
}

std::string
Profiler::GetPresentModeName()
{
   auto& state = GetProfilerState();
   const std::scoped_lock lock(state.snapshotMutex);
   return state.presentModeName;
}

void
Profiler::RecordCpuEvent(const char* name, uint64_t startNs, uint64_t durationNs, uint16_t depth,
                         ProfileCategory category)
{
   if (!IsEnabled() || name == nullptr)
   {
      return;
   }

   const auto& slot = GetThreadSlot();
   auto& buffer = *slot.buffer;
   const std::scoped_lock lock(buffer.mutex);
   if (buffer.count < MAX_EVENTS_PER_THREAD)
   {
      buffer.events.at(buffer.count) = {
         .name = name,
         .startNs = startNs,
         .durationNs = durationNs,
         .depth = depth,
         .category = category,
      };
      ++buffer.count;
   }
}

void
Profiler::SubmitGpuEvents(std::vector< GpuProfileEvent >&& events)
{
   if (!IsEnabled())
   {
      return;
   }

   auto& state = GetProfilerState();
   const std::scoped_lock lock(state.snapshotMutex);
   state.pendingGpuEvents = std::move(events);
}

void
Profiler::BeginFrame()
{
   auto& state = GetProfilerState();
   const std::scoped_lock lock(state.snapshotMutex);
   state.currentFrameStartNs = NowNs();
   state.frameActive = true;
}

void
Profiler::EndFrame()
{
   auto& state = GetProfilerState();
   if (!state.enabled.load(std::memory_order_relaxed))
   {
      return;
   }

   const uint64_t frameEndNs = NowNs();
   std::vector< std::shared_ptr< ThreadBuffer > > buffers;
   {
      const std::scoped_lock regLock(state.registryMutex);
      buffers.reserve(state.threadBuffers.size());
      std::ranges::transform(state.threadBuffers, std::back_inserter(buffers),
                             [](const std::shared_ptr< void >& erased) {
                                return std::static_pointer_cast< ThreadBuffer >(erased);
                             });
   }

   std::vector< ThreadProfileTrack > tracks;
   tracks.reserve(buffers.size());
   bool pruneDeadBuffers = false;

   for (const auto& buf : buffers)
   {
      ThreadProfileTrack track;
      {
         const std::scoped_lock bufLock(buf->mutex);
         track.threadId = buf->threadId;
         track.threadName = buf->name;
         if (buf->count > 0U)
         {
            track.events.assign(buf->events.begin(), buf->events.begin() + buf->count);
            buf->count = 0;
            buf->idleFrames = 0;
         }
         else if (!buf->alive.load(std::memory_order_relaxed))
         {
            ++buf->idleFrames;
            if (buf->idleFrames > 10U)
            {
               pruneDeadBuffers = true;
            }
         }
      }

      if (!track.events.empty())
      {
         std::ranges::sort(track.events, [](const CpuProfileEvent& lhs, const CpuProfileEvent& rhs) {
            if (lhs.startNs != rhs.startNs)
            {
               return lhs.startNs < rhs.startNs;
            }
            return lhs.depth < rhs.depth;
         });
         tracks.push_back(std::move(track));
      }
   }

   if (pruneDeadBuffers)
   {
      const std::scoped_lock regLock(state.registryMutex);
      std::erase_if(state.threadBuffers, [](const std::shared_ptr< void >& erased) {
         const auto buf = std::static_pointer_cast< ThreadBuffer >(erased);
         const std::scoped_lock bufLock(buf->mutex);
         return !buf->alive.load(std::memory_order_relaxed) && buf->count == 0U
                && buf->idleFrames > 10U;
      });
   }

   const std::scoped_lock snapLock(state.snapshotMutex);
   const uint64_t frameStartNs =
      state.frameActive && state.currentFrameStartNs <= frameEndNs ? state.currentFrameStartNs
                                                                   : frameEndNs;
   state.frameActive = false;

   ProfileFrameMetrics metrics;
   metrics.frameIndex = ++state.frameCounter;
   metrics.frameStartNs = frameStartNs;
   metrics.cpuFrameTotalNs = frameEndNs >= frameStartNs ? (frameEndNs - frameStartNs) : 0U;

   std::vector< std::pair< uint64_t, uint64_t > > syncIntervals;
   std::vector< ScopeAggregateStat > cpuStats;
   cpuStats.reserve(state.cpuAggregates.size() + 8U);

   for (const auto& track : tracks)
   {
      for (const auto& evt : track.events)
      {
         if (evt.category == ProfileCategory::Sync)
         {
            syncIntervals.emplace_back(evt.startNs, evt.startNs + evt.durationNs);
         }

         const auto statIt = std::ranges::find_if(cpuStats, [&](const ScopeAggregateStat& existing) {
            return NamesEqual(existing.name, evt.name) && existing.threadName == track.threadName;
         });
         if (statIt == cpuStats.end())
         {
            cpuStats.push_back({
               .name = evt.name,
               .threadName = track.threadName,
               .category = evt.category,
               .calls = 1,
               .lastMs = static_cast< double >(evt.durationNs) * NS_TO_MS,
            });
         }
         else
         {
            ++statIt->calls;
            statIt->lastMs += static_cast< double >(evt.durationNs) * NS_TO_MS;
         }
      }
   }

   metrics.syncWaitNs = ComputeMergedDurationNs(std::move(syncIntervals));
   metrics.cpuActiveNs = metrics.cpuFrameTotalNs > metrics.syncWaitNs
                            ? (metrics.cpuFrameTotalNs - metrics.syncWaitNs)
                            : 0U;

   for (auto& stat : cpuStats)
   {
      auto& agg = FindOrAddAggregate(state.cpuAggregates, stat.threadName, stat.name);
      agg.avgMs = agg.avgMs == 0.0
                     ? stat.lastMs
                     : (((1.0 - EMA_ALPHA) * agg.avgMs) + (EMA_ALPHA * stat.lastMs));
      agg.maxMs = std::max(agg.maxMs, stat.lastMs);
      stat.avgMs = agg.avgMs;
      stat.maxMs = agg.maxMs;
   }
   std::ranges::sort(cpuStats, [](const ScopeAggregateStat& lhs, const ScopeAggregateStat& rhs) {
      return lhs.avgMs > rhs.avgMs;
   });

   const auto& gpuEvents = state.pendingGpuEvents;
   std::vector< ScopeAggregateStat > gpuStats;
   gpuStats.reserve(gpuEvents.size());
   for (const auto& evt : gpuEvents)
   {
      if (evt.name == nullptr)
      {
         continue;
      }
      if (std::strcmp(evt.name, "GPU Frame Total") == 0)
      {
         metrics.gpuTotalNs = evt.durationNs;
      }
      else if (std::strcmp(evt.name, "Radiance Cascades") == 0)
      {
         metrics.gpuRadianceNs = evt.durationNs;
      }
      else if (std::strcmp(evt.name, "Main Render Pass") == 0)
      {
         metrics.gpuMainPassNs = evt.durationNs;
      }

      const auto statIt = std::ranges::find_if(gpuStats, [&](const ScopeAggregateStat& existing) {
         return NamesEqual(existing.name, evt.name);
      });
      if (statIt == gpuStats.end())
      {
         gpuStats.push_back({
            .name = evt.name,
            .threadName = "GPU",
            .category = ProfileCategory::GPU,
            .calls = 1,
            .lastMs = static_cast< double >(evt.durationNs) * NS_TO_MS,
         });
      }
      else
      {
         ++statIt->calls;
         statIt->lastMs += static_cast< double >(evt.durationNs) * NS_TO_MS;
      }
   }

   if (metrics.gpuTotalNs == 0U && !gpuEvents.empty())
   {
      uint64_t minStart = gpuEvents.front().startNs;
      uint64_t maxEnd = gpuEvents.front().startNs + gpuEvents.front().durationNs;
      for (const auto& evt : gpuEvents)
      {
         minStart = std::min(minStart, evt.startNs);
         maxEnd = std::max(maxEnd, evt.startNs + evt.durationNs);
      }
      metrics.gpuTotalNs = maxEnd >= minStart ? (maxEnd - minStart) : 0U;
   }

   for (auto& stat : gpuStats)
   {
      auto& agg = FindOrAddAggregate(state.gpuAggregates, "GPU", stat.name);
      agg.avgMs = agg.avgMs == 0.0
                     ? stat.lastMs
                     : (((1.0 - EMA_ALPHA) * agg.avgMs) + (EMA_ALPHA * stat.lastMs));
      agg.maxMs = std::max(agg.maxMs, stat.lastMs);
      stat.avgMs = agg.avgMs;
      stat.maxMs = agg.maxMs;
   }
   std::ranges::sort(gpuStats, [](const ScopeAggregateStat& lhs, const ScopeAggregateStat& rhs) {
      return lhs.avgMs > rhs.avgMs;
   });

   if (!state.paused.load(std::memory_order_relaxed))
   {
      state.history.at(state.historyWriteIdx) = metrics;
      state.historyWriteIdx = (state.historyWriteIdx + 1U) % HISTORY_FRAMES;
      state.historyCount = std::min(state.historyCount + 1U, HISTORY_FRAMES);

      state.latestSnapshot.metrics = metrics;
      state.latestSnapshot.cpuTracks = std::move(tracks);
      state.latestSnapshot.gpuEvents = gpuEvents;
      state.latestSnapshot.cpuStats = std::move(cpuStats);
      state.latestSnapshot.gpuStats = std::move(gpuStats);
   }
}

ProfileFrameSnapshot
Profiler::GetLatestSnapshot()
{
   auto& state = GetProfilerState();
   const std::scoped_lock lock(state.snapshotMutex);
   return state.latestSnapshot;
}

std::vector< ProfileFrameMetrics >
Profiler::GetFrameHistory()
{
   auto& state = GetProfilerState();
   const std::scoped_lock lock(state.snapshotMutex);
   std::vector< ProfileFrameMetrics > result;
   result.reserve(state.historyCount);

   const size_t start =
      state.historyCount == HISTORY_FRAMES ? state.historyWriteIdx : 0U;
   for (size_t i = 0; i < state.historyCount; ++i)
   {
      result.push_back(state.history.at((start + i) % HISTORY_FRAMES));
   }
   return result;
}

void
Profiler::ResetStats()
{
   auto& state = GetProfilerState();
   const std::scoped_lock lock(state.snapshotMutex);
   state.cpuAggregates.clear();
   state.gpuAggregates.clear();
   state.historyCount = 0;
   state.historyWriteIdx = 0;
}

void
Profiler::ResetSession()
{
   auto& state = GetProfilerState();

   std::vector< std::shared_ptr< ThreadBuffer > > buffers;
   {
      const std::scoped_lock regLock(state.registryMutex);
      buffers.reserve(state.threadBuffers.size());
      std::ranges::transform(state.threadBuffers, std::back_inserter(buffers),
                             [](const std::shared_ptr< void >& erased) {
                                return std::static_pointer_cast< ThreadBuffer >(erased);
                             });
   }

   for (const auto& buf : buffers)
   {
      const std::scoped_lock bufLock(buf->mutex);
      buf->count = 0;
      buf->idleFrames = 0;
   }

   {
      const std::scoped_lock lock(state.snapshotMutex);
      state.cpuAggregates.clear();
      state.gpuAggregates.clear();
      state.pendingGpuEvents.clear();
      state.latestSnapshot = {};
      state.historyCount = 0;
      state.historyWriteIdx = 0;
      state.frameCounter = 0;
      state.frameActive = false;
   }
}

bool
Profiler::ExportChromeTrace(const std::string& filePath)
{
   const auto snapshot = GetLatestSnapshot();
   nlohmann::json traceEvents = nlohmann::json::array();

   const uint64_t baseCpuNs = snapshot.metrics.frameStartNs;
   for (const auto& track : snapshot.cpuTracks)
   {
      traceEvents.push_back({
         {"name", "thread_name"},
         {"ph", "M"},
         {"pid", 1},
         {"tid", track.threadId},
         {"args", {{"name", track.threadName}}},
      });

      for (const auto& evt : track.events)
      {
         const double tsUs =
            evt.startNs >= baseCpuNs ? static_cast< double >(evt.startNs - baseCpuNs) / 1000.0 : 0.0;
         const double durUs = static_cast< double >(evt.durationNs) / 1000.0;
         traceEvents.push_back({
            {"name", evt.name != nullptr ? evt.name : "Unknown"},
            {"cat", "cpu"},
            {"ph", "X"},
            {"pid", 1},
            {"tid", track.threadId},
            {"ts", tsUs},
            {"dur", durUs},
         });
      }
   }

   if (!snapshot.gpuEvents.empty())
   {
      traceEvents.push_back({
         {"name", "thread_name"},
         {"ph", "M"},
         {"pid", 2},
         {"tid", 1},
         {"args", {{"name", "GPU Queue"}}},
      });

      const uint64_t baseGpuNs =
         std::ranges::min(snapshot.gpuEvents, {}, &GpuProfileEvent::startNs).startNs;

      for (const auto& evt : snapshot.gpuEvents)
      {
         const double tsUs =
            evt.startNs >= baseGpuNs ? static_cast< double >(evt.startNs - baseGpuNs) / 1000.0 : 0.0;
         const double durUs = static_cast< double >(evt.durationNs) / 1000.0;
         traceEvents.push_back({
            {"name", evt.name != nullptr ? evt.name : "Unknown"},
            {"cat", "gpu"},
            {"ph", "X"},
            {"pid", 2},
            {"tid", 1},
            {"ts", tsUs},
            {"dur", durUs},
         });
      }
   }

   std::ofstream outFile(filePath);
   if (!outFile.is_open())
   {
      return false;
   }

   outFile << nlohmann::json{{"traceEvents", traceEvents}}.dump(2);
   return outFile.good();
}

Profiler::ScopedCpuZone::ScopedCpuZone(const char* name, ProfileCategory category)
   : name_(name), category_(category), active_(Profiler::IsEnabled())
{
   if (active_)
   {
      auto& slot = GetThreadSlot();
      depth_ = slot.depth++;
      startNs_ = Profiler::NowNs();
   }
}

Profiler::ScopedCpuZone::~ScopedCpuZone()
{
   if (active_)
   {
      const uint64_t endNs = Profiler::NowNs();
      auto& slot = GetThreadSlot();
      if (slot.depth > 0U)
      {
         --slot.depth;
      }
      const uint64_t durationNs = endNs >= startNs_ ? (endNs - startNs_) : 0U;
      Profiler::RecordCpuEvent(name_, startNs_, durationNs, depth_, category_);
   }
}

} // namespace looper
