#pragma once

#include <cstdint>
#include <string>

namespace looper {

struct ProfilerUiState
{
   bool open = false;
   bool hideSyncWaits = false;
   std::string exportStatus;
};

void
RenderProfilerWindow(ProfilerUiState& state, uint32_t fps, float uiScale,
                     const char* windowTitle = "Pipeline Profiler (F3)");

} // namespace looper
