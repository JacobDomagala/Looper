#include "utils/profiler_ui.hpp"
#include "utils/file_manager.hpp"
#include "utils/profiler.hpp"

#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace looper {
namespace {
namespace profiler_ui_detail {

constexpr double PROFILER_NS_TO_MS = 1e-6;
constexpr double PROFILER_NS_TO_US = 1e-3;

ImU32
CategoryColor(ProfileCategory category, uint16_t depth)
{
   const int shade = static_cast< int >(depth % 3U) * 18;
   auto const makeCol = [shade](int r, int g, int b) {
      return IM_COL32(std::clamp(r + shade, 0, 255), std::clamp(g + shade, 0, 255),
                      std::clamp(b + shade, 0, 255), 225);
   };

   switch (category)
   {
      case ProfileCategory::Simulation:
         return makeCol(52, 132, 210);
      case ProfileCategory::Render:
         return makeCol(48, 168, 118);
      case ProfileCategory::UI:
         return makeCol(145, 92, 198);
      case ProfileCategory::IO:
         return makeCol(215, 136, 46);
      case ProfileCategory::Sync:
         return makeCol(200, 68, 68);
      case ProfileCategory::GPU:
         return makeCol(46, 178, 162);
      case ProfileCategory::General:
      default:
         return makeCol(96, 114, 134);
   }
}

std::string
FormatDuration(uint64_t durationNs)
{
   const double ms = static_cast< double >(durationNs) * PROFILER_NS_TO_MS;
   if (ms < 1.0)
   {
      const double us = static_cast< double >(durationNs) * PROFILER_NS_TO_US;
      return fmt::format("{:.1f} us", us);
   }
   return fmt::format("{:.2f} ms", ms);
}

void
DrawFrameHistoryGraph(const std::vector< ProfileFrameMetrics >& history, float uiScale)
{
   const float availWidth = std::max(ImGui::GetContentRegionAvail().x, 120.0f * uiScale);
   const ImVec2 graphSize(availWidth, 95.0f * uiScale);
   const ImVec2 origin = ImGui::GetCursorScreenPos();
   const ImVec2 bottomRight(origin.x + graphSize.x, origin.y + graphSize.y);

   ImGui::InvisibleButton("##ProfilerHistoryGraph", graphSize);
   ImDrawList* drawList = ImGui::GetWindowDrawList();

   drawList->AddRectFilled(origin, bottomRight, IM_COL32(20, 22, 27, 255), 4.0f);
   drawList->AddRect(origin, bottomRight, IM_COL32(65, 72, 84, 255), 4.0f);

   double maxMs = 18.0;
   for (const auto& frame : history)
   {
      const double wallMs = static_cast< double >(frame.cpuFrameTotalNs) * PROFILER_NS_TO_MS;
      const double gpuMs = static_cast< double >(frame.gpuTotalNs) * PROFILER_NS_TO_MS;
      maxMs = std::max({maxMs, wallMs, gpuMs});
   }
   maxMs = std::min(maxMs * 1.1, 66.0);

   auto const msToY = [&](double ms) {
      const double norm = std::clamp(ms / maxMs, 0.0, 1.0);
      return bottomRight.y - static_cast< float >(norm * static_cast< double >(graphSize.y - 6.0f))
             - 3.0f;
   };

   // Reference lines at 1 ms, 6.94 ms (144 FPS), and 16.67 ms (60 FPS).
   for (const auto& [refMs, label] :
        std::array< std::pair< double, const char* >, 3 >{{{1.0, "1ms"},
                                                           {6.94, "144Hz"},
                                                           {16.67, "60Hz"}}})
   {
      if (refMs <= maxMs)
      {
         const float y = msToY(refMs);
         drawList->AddLine(ImVec2(origin.x + 2.0f, y), ImVec2(bottomRight.x - 2.0f, y),
                           IM_COL32(90, 96, 110, 100), 1.0f);
         drawList->AddText(ImVec2(origin.x + (4.0f * uiScale), y - (13.0f * uiScale)),
                           IM_COL32(150, 158, 172, 180), label);
      }
   }

   if (history.size() >= 2U)
   {
      const float stepX = graphSize.x / static_cast< float >(Profiler::HISTORY_FRAMES - 1U);
      const float startX =
         bottomRight.x - (stepX * static_cast< float >(history.size() - 1U));

      auto const drawSeries = [&](auto getter, ImU32 color, float thickness) {
         for (size_t i = 1; i < history.size(); ++i)
         {
            const float x0 = startX + (stepX * static_cast< float >(i - 1U));
            const float x1 = startX + (stepX * static_cast< float >(i));
            const float y0 =
               msToY(static_cast< double >(getter(history.at(i - 1U))) * PROFILER_NS_TO_MS);
            const float y1 =
               msToY(static_cast< double >(getter(history.at(i))) * PROFILER_NS_TO_MS);
            drawList->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), color, thickness);
         }
      };

      drawSeries([](const ProfileFrameMetrics& m) { return m.cpuFrameTotalNs; },
                 IM_COL32(130, 136, 150, 140), 1.2f);
      drawSeries([](const ProfileFrameMetrics& m) { return m.cpuActiveNs; },
                 IM_COL32(76, 182, 245, 235), 1.8f);
      drawSeries([](const ProfileFrameMetrics& m) { return m.gpuTotalNs; },
                 IM_COL32(62, 214, 156, 245), 2.0f);
   }

   drawList->AddText(ImVec2(bottomRight.x - (265.0f * uiScale), origin.y + (4.0f * uiScale)),
                     IM_COL32(62, 214, 156, 255), "GPU");
   drawList->AddText(ImVec2(bottomRight.x - (220.0f * uiScale), origin.y + (4.0f * uiScale)),
                     IM_COL32(76, 182, 245, 255), "CPU Active");
   drawList->AddText(ImVec2(bottomRight.x - (130.0f * uiScale), origin.y + (4.0f * uiScale)),
                     IM_COL32(150, 156, 170, 220), "Frame Wall");
}

void
DrawGpuTimeline(const std::vector< GpuProfileEvent >& gpuEvents, uint64_t gpuTotalNs, float uiScale)
{
   if (gpuEvents.empty())
   {
      ImGui::TextDisabled("GPU timestamps unavailable or pending first resolved frame.");
      return;
   }

   uint64_t minStart = gpuEvents.front().startNs;
   uint64_t maxEnd = gpuEvents.front().startNs + gpuEvents.front().durationNs;
   uint16_t maxDepth = 0;
   for (const auto& evt : gpuEvents)
   {
      minStart = std::min(minStart, evt.startNs);
      maxEnd = std::max(maxEnd, evt.startNs + evt.durationNs);
      maxDepth = std::max(maxDepth, evt.depth);
   }

   const uint64_t spanNs =
      std::max< uint64_t >(maxEnd > minStart ? (maxEnd - minStart) : 1U, 1000U);
   const float rowHeight = 20.0f * uiScale;
   const float rowGap = 2.0f * uiScale;
   const float labelWidth = 100.0f * uiScale;
   const float totalHeight =
      (static_cast< float >(maxDepth + 1U) * (rowHeight + rowGap)) + (6.0f * uiScale);
   const float availWidth =
      std::max(ImGui::GetContentRegionAvail().x, labelWidth + (120.0f * uiScale));
   const float timelineWidth = availWidth - labelWidth;

   const ImVec2 origin = ImGui::GetCursorScreenPos();
   ImGui::InvisibleButton("##GpuTimelineCanvas", ImVec2(availWidth, totalHeight));
   ImDrawList* drawList = ImGui::GetWindowDrawList();

   drawList->AddRectFilled(origin, ImVec2(origin.x + availWidth, origin.y + totalHeight),
                           IM_COL32(22, 25, 31, 255), 3.0f);
   drawList->AddText(ImVec2(origin.x + (6.0f * uiScale), origin.y + (4.0f * uiScale)),
                     IM_COL32(80, 225, 175, 255), "GPU Queue");
   const auto totalLabel = FormatDuration(gpuTotalNs);
   drawList->AddText(ImVec2(origin.x + (6.0f * uiScale), origin.y + (20.0f * uiScale)),
                     IM_COL32(165, 175, 188, 220), totalLabel.c_str());

   const ImVec2 mouse = ImGui::GetIO().MousePos;
   const bool canvasHovered = ImGui::IsItemHovered();

   for (const auto& evt : gpuEvents)
   {
      const double startFrac =
         static_cast< double >(evt.startNs - minStart) / static_cast< double >(spanNs);
      const double durFrac =
         static_cast< double >(evt.durationNs) / static_cast< double >(spanNs);

      const auto timelineWidthD = static_cast< double >(timelineWidth);
      const float x0 = origin.x + labelWidth + static_cast< float >(startFrac * timelineWidthD);
      const float x1 =
         std::max(x0 + 2.0f, x0 + static_cast< float >(durFrac * timelineWidthD));
      const float y0 = origin.y + 3.0f + (static_cast< float >(evt.depth) * (rowHeight + rowGap));
      const float y1 = y0 + rowHeight;

      const ImU32 fill = CategoryColor(ProfileCategory::GPU, evt.depth);
      drawList->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), fill, 2.0f);
      drawList->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(18, 20, 24, 200), 2.0f);

      const float barWidth = x1 - x0;
      if (barWidth > 34.0f && evt.name != nullptr)
      {
         const auto barText = fmt::format("{} ({})", evt.name, FormatDuration(evt.durationNs));
         drawList->PushClipRect(ImVec2(x0 + 2.0f, y0), ImVec2(x1 - 2.0f, y1), true);
         drawList->AddText(ImVec2(x0 + 4.0f, y0 + 2.0f), IM_COL32(245, 248, 252, 255),
                           barText.c_str());
         drawList->PopClipRect();
      }

      if (canvasHovered && mouse.x >= x0 && mouse.x <= x1 && mouse.y >= y0 && mouse.y <= y1)
      {
         const double pct =
            gpuTotalNs > 0U
               ? (100.0 * static_cast< double >(evt.durationNs) / static_cast< double >(gpuTotalNs))
               : 0.0;
         const auto tip = fmt::format("GPU Pass: {}\nDuration: {} ({:.1f}% of GPU frame)",
                                      evt.name != nullptr ? evt.name : "Unknown",
                                      FormatDuration(evt.durationNs), pct);
         ImGui::SetTooltip("%s", tip.c_str());
      }
   }
}

void
DrawCpuTracksTimeline(const ProfileFrameSnapshot& snapshot, bool hideSyncWaits, float uiScale)
{
   if (snapshot.cpuTracks.empty())
   {
      ImGui::TextDisabled("No CPU thread events recorded for this frame.");
      return;
   }

   uint64_t minStart = UINT64_MAX;
   uint64_t maxEnd = 0;
   for (const auto& track : snapshot.cpuTracks)
   {
      for (const auto& evt : track.events)
      {
         if (hideSyncWaits && evt.category == ProfileCategory::Sync)
         {
            continue;
         }
         minStart = std::min(minStart, evt.startNs);
         maxEnd = std::max(maxEnd, evt.startNs + evt.durationNs);
      }
   }

   if (minStart == UINT64_MAX || maxEnd <= minStart)
   {
      ImGui::TextDisabled("No non-sync CPU events in this frame.");
      return;
   }

   const uint64_t spanNs = std::max< uint64_t >(maxEnd - minStart, 1000U);
   const float rowHeight = 19.0f * uiScale;
   const float rowGap = 2.0f * uiScale;
   const float labelWidth = 100.0f * uiScale;
   const float availWidth =
      std::max(ImGui::GetContentRegionAvail().x, labelWidth + (120.0f * uiScale));
   const float timelineWidth = availWidth - labelWidth;

   for (const auto& track : snapshot.cpuTracks)
   {
      uint16_t maxDepth = 0;
      size_t visibleCount = 0;
      for (const auto& evt : track.events)
      {
         if (hideSyncWaits && evt.category == ProfileCategory::Sync)
         {
            continue;
         }
         maxDepth = std::max(maxDepth, evt.depth);
         ++visibleCount;
      }
      if (visibleCount == 0U)
      {
         continue;
      }

      const float laneHeight =
         (static_cast< float >(maxDepth + 1U) * (rowHeight + rowGap)) + (6.0f * uiScale);
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      const auto btnId = fmt::format("##CpuTrack_{}", track.threadId);
      ImGui::InvisibleButton(btnId.c_str(), ImVec2(availWidth, laneHeight));
      ImDrawList* drawList = ImGui::GetWindowDrawList();

      drawList->AddRectFilled(origin, ImVec2(origin.x + availWidth, origin.y + laneHeight),
                              IM_COL32(25, 27, 33, 255), 3.0f);
      drawList->PushClipRect(
         origin, ImVec2(origin.x + labelWidth - (4.0f * uiScale), origin.y + laneHeight), true);
      drawList->AddText(ImVec2(origin.x + (6.0f * uiScale), origin.y + (4.0f * uiScale)),
                        IM_COL32(220, 228, 240, 255), track.threadName.c_str());
      const auto evtCountLabel = fmt::format("{} events", visibleCount);
      drawList->AddText(ImVec2(origin.x + (6.0f * uiScale), origin.y + (20.0f * uiScale)),
                        IM_COL32(140, 148, 162, 220), evtCountLabel.c_str());
      drawList->PopClipRect();

      const ImVec2 mouse = ImGui::GetIO().MousePos;
      const bool laneHovered = ImGui::IsItemHovered();

      for (const auto& evt : track.events)
      {
         if (hideSyncWaits && evt.category == ProfileCategory::Sync)
         {
            continue;
         }
         const double startFrac =
            static_cast< double >(evt.startNs - minStart) / static_cast< double >(spanNs);
         const double durFrac =
            static_cast< double >(evt.durationNs) / static_cast< double >(spanNs);

         const auto timelineWidthD = static_cast< double >(timelineWidth);
         const float x0 = origin.x + labelWidth + static_cast< float >(startFrac * timelineWidthD);
         const float x1 =
            std::max(x0 + 2.0f, x0 + static_cast< float >(durFrac * timelineWidthD));
         const float y0 = origin.y + 3.0f + (static_cast< float >(evt.depth) * (rowHeight + rowGap));
         const float y1 = y0 + rowHeight;

         const ImU32 fill = CategoryColor(evt.category, evt.depth);
         drawList->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), fill, 2.0f);
         drawList->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(18, 20, 24, 200), 2.0f);

         const float barWidth = x1 - x0;
         if (barWidth > 34.0f && evt.name != nullptr)
         {
            const auto barText = fmt::format("{} ({})", evt.name, FormatDuration(evt.durationNs));
            drawList->PushClipRect(ImVec2(x0 + 2.0f, y0), ImVec2(x1 - 2.0f, y1), true);
            drawList->AddText(ImVec2(x0 + 4.0f, y0 + 2.0f), IM_COL32(245, 248, 252, 255),
                              barText.c_str());
            drawList->PopClipRect();
         }

         if (laneHovered && mouse.x >= x0 && mouse.x <= x1 && mouse.y >= y0 && mouse.y <= y1)
         {
            const double pct =
               snapshot.metrics.cpuFrameTotalNs > 0U
                  ? (100.0 * static_cast< double >(evt.durationNs)
                     / static_cast< double >(snapshot.metrics.cpuFrameTotalNs))
                  : 0.0;
            const auto tip = fmt::format("Thread: {}\nScope: {}\nDuration: {} ({:.1f}% of frame)",
                                         track.threadName,
                                         evt.name != nullptr ? evt.name : "Unknown",
                                         FormatDuration(evt.durationNs), pct);
            ImGui::SetTooltip("%s", tip.c_str());
         }
      }
   }
}

void
DrawStatsTable(const char* tableId, const std::vector< ScopeAggregateStat >& stats,
               bool showThreadColumn, float uiScale)
{
   const int cols = showThreadColumn ? 6 : 5;
   const auto tableFlags = static_cast< ImGuiTableFlags >(
      static_cast< uint32_t >(ImGuiTableFlags_Borders)
      | static_cast< uint32_t >(ImGuiTableFlags_RowBg)
      | static_cast< uint32_t >(ImGuiTableFlags_SizingStretchProp));
   if (!ImGui::BeginTable(tableId, cols, tableFlags))
   {
      return;
   }

   ImGui::TableSetupColumn("Scope", ImGuiTableColumnFlags_WidthStretch, 2.4f);
   if (showThreadColumn)
   {
      ImGui::TableSetupColumn("Thread", ImGuiTableColumnFlags_WidthStretch, 1.0f);
   }
   ImGui::TableSetupColumn("Calls", ImGuiTableColumnFlags_WidthFixed, 45.0f * uiScale);
   ImGui::TableSetupColumn("Last (ms)", ImGuiTableColumnFlags_WidthFixed, 75.0f * uiScale);
   ImGui::TableSetupColumn("Avg (ms)", ImGuiTableColumnFlags_WidthFixed, 75.0f * uiScale);
   ImGui::TableSetupColumn("Max (ms)", ImGuiTableColumnFlags_WidthFixed, 75.0f * uiScale);
   ImGui::TableHeadersRow();

   for (const auto& stat : stats)
   {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(stat.name != nullptr ? stat.name : "Unknown");
      if (showThreadColumn)
      {
         ImGui::TableNextColumn();
         ImGui::TextUnformatted(stat.threadName.c_str());
      }
      ImGui::TableNextColumn();
      const auto callsStr = fmt::format("{}", stat.calls);
      ImGui::TextUnformatted(callsStr.c_str());
      ImGui::TableNextColumn();
      const auto lastStr = fmt::format("{:.3f}", stat.lastMs);
      ImGui::TextUnformatted(lastStr.c_str());
      ImGui::TableNextColumn();
      const auto avgStr = fmt::format("{:.3f}", stat.avgMs);
      ImGui::TextUnformatted(avgStr.c_str());
      ImGui::TableNextColumn();
      const auto maxStr = fmt::format("{:.3f}", stat.maxMs);
      ImGui::TextUnformatted(maxStr.c_str());
   }

   ImGui::EndTable();
}

} // namespace profiler_ui_detail
} // namespace

void
RenderProfilerWindow(ProfilerUiState& state, uint32_t fps, float uiScale, const char* windowTitle)
{
   if (!state.open)
   {
      return;
   }

   ImGui::SetNextWindowSize(ImVec2(820.0f * uiScale, 600.0f * uiScale), ImGuiCond_FirstUseEver);
   if (!ImGui::Begin(windowTitle != nullptr ? windowTitle : "Pipeline Profiler (F3)", &state.open))
   {
      ImGui::End();
      return;
   }

   const auto gpuInfo =
      fmt::format("{}  |  Present: {}", Profiler::GetGpuName(), Profiler::GetPresentModeName());
   ImGui::TextUnformatted(gpuInfo.c_str());

   const bool paused = Profiler::IsPaused();
   if (ImGui::Button(paused ? "Resume##ProfilerPause" : "Pause##ProfilerPause"))
   {
      Profiler::SetPaused(!paused);
   }
   ImGui::SameLine();
   if (ImGui::Button("Reset Stats##ProfilerReset"))
   {
      Profiler::ResetStats();
   }
   ImGui::SameLine();
   if (ImGui::Button("Export Trace JSON##ProfilerExport"))
   {
      const auto tracePath = (ROOT_DIR / "build" / "looper_trace.json").string();
      if (Profiler::ExportChromeTrace(tracePath))
      {
         state.exportStatus = fmt::format("Saved: {}", tracePath);
      }
      else
      {
         state.exportStatus = "Failed to export trace JSON";
      }
   }
   ImGui::SameLine();
   ImGui::Checkbox("Hide VSync/Sync waits in CPU lane", &state.hideSyncWaits);

   if (!state.exportStatus.empty())
   {
      ImGui::TextDisabled("%s", state.exportStatus.c_str());
   }

   const auto snapshot = Profiler::GetLatestSnapshot();
   const auto history = Profiler::GetFrameHistory();
   const auto& m = snapshot.metrics;

   ImGui::Separator();
   const auto summary = fmt::format(
      "FPS: {}   |   Actual GPU: {} (Radiance: {}, Main: {})   |   CPU Active: {}   |   Sync/VSync: {}",
      fps, profiler_ui_detail::FormatDuration(m.gpuTotalNs),
      profiler_ui_detail::FormatDuration(m.gpuRadianceNs),
      profiler_ui_detail::FormatDuration(m.gpuMainPassNs),
      profiler_ui_detail::FormatDuration(m.cpuActiveNs),
      profiler_ui_detail::FormatDuration(m.syncWaitNs));
   ImGui::TextUnformatted(summary.c_str());

   profiler_ui_detail::DrawFrameHistoryGraph(history, uiScale);

   ImGui::Separator();
   ImGui::TextUnformatted("Timeline (GPU Queue + CPU Threads)");
   profiler_ui_detail::DrawGpuTimeline(snapshot.gpuEvents, m.gpuTotalNs, uiScale);
   profiler_ui_detail::DrawCpuTracksTimeline(snapshot, state.hideSyncWaits, uiScale);

   ImGui::Separator();
   if (ImGui::CollapsingHeader("GPU Passes Breakdown", ImGuiTreeNodeFlags_DefaultOpen))
   {
      profiler_ui_detail::DrawStatsTable("GpuStatsTable", snapshot.gpuStats, false, uiScale);
   }

   if (ImGui::CollapsingHeader("CPU Scopes Breakdown (Per Thread)", ImGuiTreeNodeFlags_DefaultOpen))
   {
      profiler_ui_detail::DrawStatsTable("CpuStatsTable", snapshot.cpuStats, true, uiScale);
   }

   ImGui::End();
}

} // namespace looper
