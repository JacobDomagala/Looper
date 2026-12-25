#include "editor.hpp"
#include "editor_gui.hpp"

#include <algorithm>

namespace looper {

void
EditorGUI::ToggleProfilerWindow()
{
   profilerUi_.open = !profilerUi_.open;
}

bool
EditorGUI::IsProfilerWindowOpen() const
{
   return profilerUi_.open;
}

void
EditorGUI::RenderProfilerWindow()
{
   const auto fps = static_cast< uint32_t >(std::max(parent_.GetFramesLastSecond(), 0));
   looper::RenderProfilerWindow(profilerUi_, fps, uiScale_, "Pipeline Profiler (F3)");
}

} // namespace looper
