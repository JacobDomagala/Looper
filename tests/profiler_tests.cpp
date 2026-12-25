#include "core/thread_pool.hpp"
#include "utils/profiler.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace looper;

namespace {

void
Require(bool condition, const char* message)
{
   if (!condition)
   {
      throw std::runtime_error(message);
   }
}

void
TestMultiThreadedAndGpuProfiling()
{
   Profiler::SetEnabled(true);
   Profiler::SetPaused(false);
   Profiler::ResetStats();
   Profiler::SetThreadName("Main");
   Profiler::SetGpuInfo("Test GPU", "FIFO (VSync)");

   Profiler::BeginFrame();

   {
      LOOPER_PROFILE_SCOPE_CAT("Outer Work", ProfileCategory::Simulation);
      {
         LOOPER_PROFILE_SCOPE_CAT("Inner Work", ProfileCategory::Render);
         std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
   }

   {
      LOOPER_PROFILE_SCOPE_CAT("Sync: Acquire Image", ProfileCategory::Sync);
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
   }

   {
      ThreadPool pool(2);
      std::vector< std::future< void > > futures;
      futures.reserve(4);
      for (int i = 0; i < 4; ++i)
      {
         futures.push_back(pool.enqueue([] {
            LOOPER_PROFILE_SCOPE_CAT("Worker Decode", ProfileCategory::IO);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
         }));
      }
      for (auto& fut : futures)
      {
         fut.get();
      }
   }

   Profiler::SubmitGpuEvents({
      {.name = "GPU Frame Total", .startNs = 1000, .durationNs = 850000, .depth = 0},
      {.name = "Radiance Cascades", .startNs = 1000, .durationNs = 500000, .depth = 1},
      {.name = "RC: Scene Capture", .startNs = 1000, .durationNs = 150000, .depth = 2},
      {.name = "Main Render Pass", .startNs = 510000, .durationNs = 340000, .depth = 1},
   });

   Profiler::EndFrame();

   const auto snap = Profiler::GetLatestSnapshot();
   Require(snap.metrics.frameIndex >= 1U, "Frame index must advance");
   Require(snap.metrics.syncWaitNs > 0U, "Sync wait duration must be tracked separately");
   Require(snap.metrics.cpuActiveNs + snap.metrics.syncWaitNs == snap.metrics.cpuFrameTotalNs,
           "CPU active + sync wait must equal total CPU frame duration");
   Require(snap.metrics.gpuTotalNs == 850000U, "GPU Frame Total must match submitted timestamp");
   Require(snap.metrics.gpuRadianceNs == 500000U, "GPU Radiance Cascades duration must match");
   Require(snap.metrics.gpuMainPassNs == 340000U, "GPU Main Render Pass duration must match");
   Require(snap.cpuTracks.size() >= 2U, "Main and Worker thread tracks must both be recorded");

   const bool hasMainTrack = std::ranges::any_of(snap.cpuTracks, [](const auto& track) {
      return track.threadName == "Main" && track.events.size() >= 3U;
   });
   const bool hasWorkerTrack = std::ranges::any_of(snap.cpuTracks, [](const auto& track) {
      return track.threadName.starts_with("Worker-") && !track.events.empty();
   });
   Require(hasMainTrack, "Main thread track must contain recorded scopes");
   Require(hasWorkerTrack, "Worker thread track must contain recorded scopes");

   // Verify pause freezes snapshot.
   const uint64_t pausedFrameIdx = snap.metrics.frameIndex;
   Profiler::SetPaused(true);
   Profiler::BeginFrame();
   {
      LOOPER_PROFILE_SCOPE("Paused Frame Scope");
   }
   Profiler::EndFrame();
   Require(Profiler::GetLatestSnapshot().metrics.frameIndex == pausedFrameIdx,
           "Paused profiler must keep snapshot frozen");
   Profiler::SetPaused(false);

   // Verify Chrome Trace JSON export.
   const auto tracePath = std::filesystem::temp_directory_path() / "looper_profiler_test_trace.json";
   Require(Profiler::ExportChromeTrace(tracePath.string()),
           "Chrome Trace export must write valid file");
   {
      std::ifstream in(tracePath);
      nlohmann::json parsed;
      in >> parsed;
      Require(parsed.contains("traceEvents") && parsed.at("traceEvents").is_array()
                 && parsed.at("traceEvents").size() >= 6U,
              "Exported trace JSON must contain CPU and GPU events");
   }
   std::filesystem::remove(tracePath);

   // Verify rolling history caps cleanly at HISTORY_FRAMES.
   for (size_t i = 0; i < Profiler::HISTORY_FRAMES + 10U; ++i)
   {
      Profiler::BeginFrame();
      Profiler::EndFrame();
   }
   Require(Profiler::GetFrameHistory().size() == Profiler::HISTORY_FRAMES,
           "Rolling history must cap at HISTORY_FRAMES");

   // Verify ResetSession completely isolates sessions (e.g. Editor -> Game transition).
   Profiler::ResetSession();
   const auto clearedSnap = Profiler::GetLatestSnapshot();
   Require(Profiler::GetFrameHistory().empty(),
           "ResetSession must clear frame history");
   Require(clearedSnap.metrics.frameIndex == 0U && clearedSnap.cpuTracks.empty()
              && clearedSnap.gpuEvents.empty() && clearedSnap.cpuStats.empty()
              && clearedSnap.gpuStats.empty(),
           "ResetSession must clear snapshot, tracks, GPU events, and scope aggregates");

   // Subsequent session frames must contain ONLY scopes from the new session.
   Profiler::BeginFrame();
   {
      LOOPER_PROFILE_SCOPE_CAT("Game Update Only", ProfileCategory::Simulation);
   }
   Profiler::EndFrame();
   const auto gameSnap = Profiler::GetLatestSnapshot();
   Require(gameSnap.metrics.frameIndex == 1U, "New session frame index must restart at 1");
   const bool hasGameScope = std::ranges::any_of(gameSnap.cpuStats, [](const auto& stat) {
      return stat.name != nullptr && std::string_view(stat.name) == "Game Update Only";
   });
   const bool hasOldScope = std::ranges::any_of(gameSnap.cpuStats, [](const auto& stat) {
      return stat.name != nullptr && std::string_view(stat.name) == "Outer Work";
   });
   Require(hasGameScope && !hasOldScope,
           "New session must contain only new-session scopes and zero leaked prior scopes");
}

} // namespace

int
main()
try
{
   TestMultiThreadedAndGpuProfiling();
   std::cout << "Profiler multi-threaded CPU, GPU, pause, history, and trace export tests passed\n";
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
