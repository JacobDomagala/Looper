#include "animatable.hpp"
#include "audio/audio_engine.hpp"
#include "editor.hpp"
#include "editor_gui.hpp"
#include "game/weapon.hpp"
#include "game_object.hpp"
#include "helpers.hpp"
#include "icons.hpp"
#include "input/input_manager.hpp"
#include "renderer/renderer.hpp"
#include "renderer/shader.hpp"
#include "renderer/texture.hpp"
#include "renderer/types.hpp"
#include "renderer/vulkan_common.hpp"
#include "types.hpp"
#include "utils/file_manager.hpp"
#include "utils/profiler.hpp"

#include <GLFW/glfw3.h>
#include <fmt/format.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <cstdint>


namespace looper {

void
EditorGUI::RenderCreateNewLevelWindow()
{
   const auto halfSize = windowSize_ / 2.0f;
   std::unordered_map< std::string, glm::ivec2 > sizes = {
      {"Small", glm::ivec2{8192, 8192}},
      {"Medium", glm::ivec2{16384, 16384}},
      {"Large", glm::ivec2{65536, 65536}},
   };

   static std::string name = "DummyLevelName";
   static std::string currentSize = "Small";
   static glm::ivec2 size = sizes[currentSize];

   const float modalW = 300.0f * uiScale_;
   const float modalH = 180.0f * uiScale_;
   ImGui::SetNextWindowPos({halfSize.x - (modalW / 2.0f), halfSize.y - (modalH / 2.0f)});
   ImGui::SetNextWindowSize({modalW, modalH});
   ImGui::Begin("Create New", nullptr, ImGuiWindowFlags_NoResize);

   ImGui::Text("Size:");
   BlankLine(ImVec2(2.0f * uiScale_, 0.0f));
   ImGui::SameLine();
   ImGui::SetNextItemWidth(ImGui::GetWindowWidth() * 0.6f);

   const auto items = std::to_array< std::string >({"Small", "Medium", "Large"});
   // The second parameter is the label previewed before opening the combo.
   if (ImGui::BeginCombo("##combo", currentSize.c_str()))
   {
      for (const auto& item : items)
      {
         if (ImGui::Selectable(item.c_str()))
         {
            size = sizes.at(item);
            currentSize = item;
         }
      }
      ImGui::EndCombo();
   }

   ImGui::Dummy(ImVec2(0.0f, 5.0f * uiScale_));

   ImGui::Text("Name:");
   ImGui::Dummy(ImVec2(2.0f * uiScale_, 0.0f));
   ImGui::SameLine();
   ImGui::SetNextItemWidth(ImGui::GetWindowWidth() * 0.6f);

   ImGui::InputText("##Name", name.data(), name.capacity() + 1);

   ImGui::Dummy(ImVec2(0.0f, 5.0f * uiScale_));
   ImGui::Dummy(ImVec2(ImGui::GetWindowWidth() / 10.0f, 0.0f));
   ImGui::SameLine();
   // ImGui::SetCursorPosX((ImGui::GetWindowWidth() - 300) / 2);
   if (ImGui::Button("Create", {ImGui::GetWindowWidth() / 3.0f, 35.0f * uiScale_}))
   {
      parent_.CreateLevel(name, size);
      createPushed_ = false;
   }
   ImGui::SameLine();
   ImGui::Dummy(ImVec2(2.0f * uiScale_, 0.0f));
   ImGui::SameLine();
   if (ImGui::Button("Cancel", {ImGui::GetWindowWidth() / 3.0f, 35.0f * uiScale_}))
   {
      createPushed_ = false;
   }

   ImGui::End();
}

void
EditorGUI::RenderExitWindow()
{
   const auto halfSize = windowSize_ / 2.0f;
   const float modalW = 240.0f * uiScale_;
   const float modalH = 120.0f * uiScale_;

   ImGui::SetNextWindowPos({halfSize.x - (modalW / 2.0f), halfSize.y - (modalH / 2.0f)});
   ImGui::SetNextWindowSize({modalW, modalH});
   ImGui::Begin("Exit", nullptr, ImGuiWindowFlags_NoResize);

   ImGui::SetNextItemWidth(ImGui::GetWindowWidth() * 0.6f);

   ImGui::Text("Do you want to exit?");
   ImGui::Dummy(ImVec2(2.0f * uiScale_, 0.0f));

   ImGui::Dummy(ImVec2(0.0f, 5.0f * uiScale_));
   ImGui::Dummy(ImVec2(ImGui::GetWindowWidth() / 10.0f, 0.0f));
   ImGui::SameLine();
   // ImGui::SetCursorPosX((ImGui::GetWindowWidth() - 300) / 2);
   if (ImGui::Button("Exit", {ImGui::GetWindowWidth() / 3.0f, 35.0f * uiScale_}))
   {
      parent_.Shutdown();
   }
   ImGui::SameLine();
   ImGui::Dummy(ImVec2(2.0f * uiScale_, 0.0f));
   ImGui::SameLine();
   if (ImGui::Button("Cancel", {ImGui::GetWindowWidth() / 3.0f, 35.0f * uiScale_}))
   {
      exitPushed_ = false;
   }

   ImGui::End();
}

void
EditorGUI::RenderMainPanel()
{
   ImGui::SetNextWindowPos({0, 0});
   ImGui::SetNextWindowSize(ImVec2(windowWidth_, toolsWindowHeight_));
   ImGui::Begin("Tools");

   if (ImGui::BeginTable("MainTable", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg))
   {
      CreateActionRow(
         [this] {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.0f, 0.5f, 0.0f, 0.8f});
            ImGui::BeginDisabled(currentLevel_ == nullptr);
            if (ImGui::Button(ICON_FA_PLAY "Play", ImVec2(-FLT_MIN, 0.0f)))
            {
               parent_.AddToWorkQueue([this] { parent_.PlayLevel(); });
            }

            ImGui::PopStyleColor(1);
         },

         [this] {
            if (ImGui::Button("Save", ImVec2(-FLT_MIN, 0.0f)))
            {
               parent_.AddToWorkQueue([this] {
                  auto const levelName =
                     FileManager::FileDialog(LEVELS_DIR, {{"DGame Level file", "dgl"}}, true);
                  ImGui::GetIO().ClearEventsQueue();
                  ImGui::GetIO().ClearInputKeys();
                  parent_.GetWindow().MakeFocus();
                  if (!levelName.empty())
                  {
                     parent_.SaveLevel(levelName);
                  }
               });
            }
            ImGui::EndDisabled();
         },

         [this] {
            if (ImGui::Button("Load", ImVec2(-FLT_MIN, 0.0f)))
            {
               parent_.AddToWorkQueue([this] {
                  auto const levelName =
                     FileManager::FileDialog(LEVELS_DIR, {{"DGame Level file", "dgl"}}, false);
                  ImGui::GetIO().ClearEventsQueue();
                  ImGui::GetIO().ClearInputKeys();
                  parent_.GetWindow().MakeFocus();
                  if (!levelName.empty())
                  {
                     parent_.LoadLevel(levelName);
                  }
               });
            }
         },

         [this] {
            if (ImGui::Button("Create", ImVec2(-FLT_MIN, 0.0f)) or createPushed_)
            {
               createPushed_ = true;
               RenderCreateNewLevelWindow();
            }
         });

      ImGui::EndTable();
   }

   if (ImGui::BeginTable("UndoRedoTable", 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg))
   {
      CreateActionRow(
         [this] {
            const bool canUndo = currentLevel_ != nullptr && CanUndo();
            ImGui::BeginDisabled(!canUndo);
            if (ImGui::Button(ICON_FA_ARROW_ROTATE_LEFT " Undo", ImVec2(-FLT_MIN, 0.0f)))
            {
               parent_.AddToWorkQueue([this] { Undo(); });
            }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            {
               if (canUndo)
               {
                  const auto label = GetUndoLabel();
                  ImGui::SetTooltip("Undo %.*s (Ctrl+Z)", static_cast< int >(label.size()),
                                    label.data());
               }
               else
               {
                  ImGui::SetTooltip("Nothing to undo (Ctrl+Z)");
               }
            }
         },
         [this] {
            const bool canRedo = currentLevel_ != nullptr && CanRedo();
            ImGui::BeginDisabled(!canRedo);
            if (ImGui::Button(ICON_FA_ARROW_ROTATE_RIGHT " Redo", ImVec2(-FLT_MIN, 0.0f)))
            {
               parent_.AddToWorkQueue([this] { Redo(); });
            }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            {
               if (canRedo)
               {
                  const auto label = GetRedoLabel();
                  ImGui::SetTooltip("Redo %.*s (Ctrl+Y / Ctrl+Shift+Z)",
                                    static_cast< int >(label.size()), label.data());
               }
               else
               {
                  ImGui::SetTooltip("Nothing to redo (Ctrl+Y / Ctrl+Shift+Z)");
               }
            }
         });

      ImGui::EndTable();
   }

   ImGui::End();
}

void
EditorGUI::RenderLevelMenu() // NOLINT
{
   ImGui::SetNextWindowPos({0, toolsWindowHeight_});
   ImGui::SetNextWindowSize(ImVec2(windowWidth_, levelWindowHeight_));
   ImGui::Begin("Level");
   ImGui::SetNextItemOpen(true);
   if (ImGui::CollapsingHeader("General") && ImGui::BeginTable("LevelTable", 2))

   {
      CreateRow("Size", fmt::format("{:.0f}, {:.0f}", currentLevel_->GetSprite().GetSize().x,
                                    currentLevel_->GetSprite().GetSize().y));

      CreateActionRowLabel("Render grid", [this] {
         auto [drawGrid, gridSize] = parent_.GetGridData();
         if (ImGui::Checkbox("##Render grid", &drawGrid))
         {
            parent_.SetGridData(drawGrid, gridSize);
         }
      });

      CreateActionRowLabel("Render collision", [this] {
         auto renderPathfinderNodes = parent_.GetRenderNodes();
         if (ImGui::Checkbox("##Render collision", &renderPathfinderNodes))
         {
            parent_.RenderNodes(renderPathfinderNodes);
         }
      });

      CreateActionRowLabel("Animate sprites", [this] {
         auto animateSprites = parent_.GetPreviewSpriteAnimations();
         if (ImGui::Checkbox("##Animate sprites", &animateSprites))
         {
            parent_.SetPreviewSpriteAnimations(animateSprites);
         }
      });

      CreateActionRowLabel("Animate paths", [this] {
         auto animatePaths = parent_.GetPreviewPathAnimations();
         if (ImGui::Checkbox("##Animate paths", &animatePaths))
         {
            parent_.SetPreviewPathAnimations(animatePaths);
         }
      });

      CreateActionRowLabel("Animate lights", [this] {
         auto animateLights = currentLevel_->GetPreviewDynamicLights();
         if (ImGui::Checkbox("##Animate lights", &animateLights))
         {
            currentLevel_->SetPreviewDynamicLights(animateLights);
         }
      });

      CreateActionRowLabel("Show emitters", [this] {
         auto showEmitters = parent_.GetShowEmitters();
         if (ImGui::Checkbox("##Show emitters", &showEmitters))
         {
            parent_.SetShowEmitters(showEmitters);
         }
      });

      CreateActionRowLabel("Preview audio", [this] {
         auto previewAudio = parent_.GetPreviewAudio();
         if (ImGui::Checkbox("##Preview audio", &previewAudio))
         {
            parent_.SetPreviewAudio(previewAudio);
         }
      });

      CreateActionRowLabel("Preview fog of war", [this] {
         auto previewFog = parent_.GetPreviewFogOfWar();
         if (ImGui::Checkbox("##Preview fog of war", &previewFog))
         {
            parent_.SetPreviewFogOfWar(previewFog);
         }
      });

      CreateActionRowLabel(
         "RenderLayer", [this] {
            const auto items = std::to_array< std::string >(
               {"All", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10"});
            const auto layer = parent_.GetRenderLayerToDraw();
            if (ImGui::BeginCombo(
                   "##combo",
                   fmt::format("{}", layer == -1 ? "All" : std::to_string(layer)).c_str()))
            {
               for (const auto& item : items)
               {
                  if (ImGui::Selectable(item.c_str()))
                  {
                     parent_.SetRenderLayerToDraw(item == "All" ? -1 : std::stoi(item));
                  }
               }
               ImGui::EndCombo();
            }
         });

      ImGui::EndTable();
   }


   if (ImGui::CollapsingHeader("Lighting"))
   {
      auto settings = currentLevel_->GetLightingSettings();
      const auto beginLightingWidget = [this](const renderer::LightingSettings& before,
                                              std::string_view label, uint32_t widgetID) {
         if (hasPendingLightingEdit_ && pendingLightingWidgetID_ == widgetID)
         {
            return;
         }
         FlushPendingUIEdits();
         pendingBeforeLighting_ = before;
         pendingLightingLabel_ = std::string(label);
         pendingLightingWidgetID_ = widgetID;
         hasPendingLightingEdit_ = true;
      };

      const auto finishLightingWidgetIfDiscrete = [this] {
         if (hasPendingLightingEdit_ && !ImGui::IsItemActive())
         {
            FlushPendingUIEdits();
         }
      };

      const auto beforeEnabled = settings;
      if (ImGui::Checkbox("Radiance cascades", &settings.enabled))
      {
         currentLevel_->SetLightingSettings(settings);
         RecordLevelLightingEdit(beforeEnabled, currentLevel_->GetLightingSettings(),
                                 "Toggle Radiance Cascades");
      }

      const auto beforeAmbient = settings;
      if (ImGui::SliderFloat("Ambient light", &settings.ambient, 0.0f, 1.0f))
      {
         beginLightingWidget(beforeAmbient, "Change Ambient Light", ImGui::GetItemID());
         currentLevel_->SetLightingSettings(settings);
         finishLightingWidgetIfDiscrete();
      }
      if (ImGui::IsItemDeactivatedAfterEdit())
      {
         FlushPendingUIEdits();
      }

      const auto beforeIntensity = settings;
      if (ImGui::SliderFloat("Light intensity", &settings.intensity, 0.0f, 10.0f))
      {
         beginLightingWidget(beforeIntensity, "Change Light Intensity", ImGui::GetItemID());
         currentLevel_->SetLightingSettings(settings);
         finishLightingWidgetIfDiscrete();
      }
      if (ImGui::IsItemDeactivatedAfterEdit())
      {
         FlushPendingUIEdits();
      }

      const auto beforeMargin = settings;
      if (ImGui::SliderFloat("Off-screen margin", &settings.offscreenMargin, 0.0f, 2.0f,
                             "%.2f views"))
      {
         beginLightingWidget(beforeMargin, "Change Off-screen Margin", ImGui::GetItemID());
         currentLevel_->SetLightingSettings(settings);
         finishLightingWidgetIfDiscrete();
      }
      if (ImGui::IsItemDeactivatedAfterEdit())
      {
         FlushPendingUIEdits();
      }
      if (ImGui::IsItemHovered())
      {
         ImGui::SetTooltip(
            "Extra view width/height on each side. 0.5 adds half a view beyond each edge.\n"
            "Larger margins reach farther but reduce lighting detail.");
      }

      const auto beforeBounce = settings;
      if (ImGui::SliderFloat("Bounce GI", &settings.bounce, 0.0f, 0.9f, "%.2f"))
      {
         beginLightingWidget(beforeBounce, "Change Bounce GI", ImGui::GetItemID());
         currentLevel_->SetLightingSettings(settings);
         finishLightingWidgetIfDiscrete();
      }
      if (ImGui::IsItemDeactivatedAfterEdit())
      {
         FlushPendingUIEdits();
      }
      if (ImGui::IsItemHovered())
      {
         ImGui::SetTooltip(
            "Diffuse bounce intensity from previous frame irradiance on lit occluders.\n"
            "0 disables bounce GI for zero temporal lag.");
      }
      ImGui::TextWrapped(
         "Add a standalone Light Emitter or attach one to any Game Object in its Emitters panel.");
   }

   if (ImGui::CollapsingHeader("Fog of War"))
   {
      auto settings = currentLevel_->GetFogOfWarSettings();
      const auto beginFogWidget = [this](const renderer::FogOfWarSettings& before,
                                         std::string_view label, uint32_t widgetID) {
         if (hasPendingFogOfWarEdit_ && pendingFogOfWarWidgetID_ == widgetID)
         {
            return;
         }
         FlushPendingUIEdits();
         pendingBeforeFogOfWar_ = before;
         pendingFogOfWarLabel_ = std::string(label);
         pendingFogOfWarWidgetID_ = widgetID;
         hasPendingFogOfWarEdit_ = true;
      };

      const auto finishFogWidgetIfDiscrete = [this] {
         if (hasPendingFogOfWarEdit_ && !ImGui::IsItemActive())
         {
            FlushPendingUIEdits();
         }
      };

      const auto beforeEnabled = settings;
      if (ImGui::Checkbox("Enable fog of war", &settings.enabled))
      {
         currentLevel_->SetFogOfWarSettings(settings);
         RecordLevelFogOfWarEdit(beforeEnabled, currentLevel_->GetFogOfWarSettings(),
                                 "Toggle Fog of War");
      }

      const auto beforeMemory = settings;
      if (ImGui::Checkbox("Explore memory", &settings.exploreMemory))
      {
         currentLevel_->SetFogOfWarSettings(settings);
         RecordLevelFogOfWarEdit(beforeMemory, currentLevel_->GetFogOfWarSettings(),
                                 "Toggle Fog Explore Memory");
      }
      if (ImGui::IsItemHovered())
      {
         ImGui::SetTooltip(
            "Unexplored areas remain pitch black; previously seen areas stay dimly visible\n"
            "as static map memory while enemies remain hidden outside line of sight.");
      }

      const auto beforeHideEnemies = settings;
      if (ImGui::Checkbox("Hide enemies outside FOV", &settings.hideEnemiesOutsideFov))
      {
         currentLevel_->SetFogOfWarSettings(settings);
         RecordLevelFogOfWarEdit(beforeHideEnemies, currentLevel_->GetFogOfWarSettings(),
                                 "Toggle Hide Enemies Outside FOV");
      }

      const auto beforeDist = settings;
      if (ImGui::SliderFloat("View distance", &settings.viewDistance, 0.0f, 4000.0f,
                             settings.viewDistance <= 1.0f ? "Full screen" : "%.0f"))
      {
         beginFogWidget(beforeDist, "Change View Distance", ImGui::GetItemID());
         currentLevel_->SetFogOfWarSettings(settings);
         finishFogWidgetIfDiscrete();
      }
      if (ImGui::IsItemDeactivatedAfterEdit())
      {
         FlushPendingUIEdits();
      }

      const auto beforeBrightness = settings;
      if (ImGui::SliderFloat("Explored brightness", &settings.exploredBrightness, 0.0f, 1.0f,
                             "%.2f"))
      {
         beginFogWidget(beforeBrightness, "Change Explored Brightness", ImGui::GetItemID());
         currentLevel_->SetFogOfWarSettings(settings);
         finishFogWidgetIfDiscrete();
      }
      if (ImGui::IsItemDeactivatedAfterEdit())
      {
         FlushPendingUIEdits();
      }

      const auto beforeDesat = settings;
      if (ImGui::SliderFloat("Explored desaturation", &settings.exploredDesaturation, 0.0f, 1.0f,
                             "%.2f"))
      {
         beginFogWidget(beforeDesat, "Change Explored Desaturation", ImGui::GetItemID());
         currentLevel_->SetFogOfWarSettings(settings);
         finishFogWidgetIfDiscrete();
      }
      if (ImGui::IsItemDeactivatedAfterEdit())
      {
         FlushPendingUIEdits();
      }

      const auto beforeWallReveal = settings;
      if (ImGui::SliderFloat("Wall reveal depth", &settings.wallRevealDepth, 0.0f, 200.0f,
                             "%.0f"))
      {
         beginFogWidget(beforeWallReveal, "Change Wall Reveal Depth", ImGui::GetItemID());
         currentLevel_->SetFogOfWarSettings(settings);
         finishFogWidgetIfDiscrete();
      }
      if (ImGui::IsItemDeactivatedAfterEdit())
      {
         FlushPendingUIEdits();
      }

      const auto beforeWallOp = settings;
      if (ImGui::SliderFloat("Wall opacity threshold", &settings.wallOpacityThreshold, 0.1f, 1.0f,
                             "%.2f"))
      {
         beginFogWidget(beforeWallOp, "Change Wall Opacity Threshold", ImGui::GetItemID());
         currentLevel_->SetFogOfWarSettings(settings);
         finishFogWidgetIfDiscrete();
      }
      if (ImGui::IsItemDeactivatedAfterEdit())
      {
         FlushPendingUIEdits();
      }

      const auto beforeSoft = settings;
      if (ImGui::SliderFloat("Shadow softness", &settings.shadowSoftness, 0.0f, 1.0f, "%.2f"))
      {
         beginFogWidget(beforeSoft, "Change Shadow Softness", ImGui::GetItemID());
         currentLevel_->SetFogOfWarSettings(settings);
         finishFogWidgetIfDiscrete();
      }
      if (ImGui::IsItemDeactivatedAfterEdit())
      {
         FlushPendingUIEdits();
      }

      if (ImGui::Button("Reset explored fog"))
      {
         renderer::GetRenderData().fogOfWarPass.ResetExplored();
      }
   }

   if (ImGui::CollapsingHeader("Audio"))
   {
      auto settings = audio::AudioEngine::GetSettings();
      bool changed = false;
      changed |= ImGui::Checkbox("Mute audio", &settings.muted);
      changed |= ImGui::SliderFloat("Master", &settings.masterVolume, 0.0f, 1.5f, "%.2f");
      changed |= ImGui::SliderFloat("SFX", &settings.sfxVolume, 0.0f, 1.5f, "%.2f");
      changed |= ImGui::SliderFloat("Music", &settings.musicVolume, 0.0f, 1.5f, "%.2f");
      changed |= ImGui::SliderFloat("Ambient", &settings.ambientVolume, 0.0f, 1.5f, "%.2f");
      if (changed)
      {
         audio::AudioEngine::ApplySettings(settings);
      }
      if (!audio::AudioEngine::HasAudioDevice())
      {
         ImGui::TextDisabled("No audio output device detected.");
      }
   }

   ImGui::SetNextItemOpen(true);
   if (ImGui::CollapsingHeader("Objects"))
   {
      const auto filterObjects =
         std::to_array< std::string >({"All", "Enemy", "Player", "Object", "Emitter"});

      // NOLINTNEXTLINE
      static Object::ID searchID = 0;

      DrawWidget("Filter by Group", [this] {
         FillWidth();

         // The second parameter is the label previewed before opening the combo.
         if (ImGui::BeginCombo("##filterByGroup", filterGroup_.c_str()))
         {
            if (ImGui::Selectable("All", filterGroup_ == "All"))
            {
               filterGroup_ = "All";
            }
            auto const selected =
               std::find_if(groupNames_.begin() + 1, groupNames_.end(),
                            [](const auto& group) { return ImGui::Selectable(group.c_str()); });
            if (selected != groupNames_.end())
            {
               filterGroup_ = *selected;
            }

            ImGui::EndCombo();
         }
      });

      DrawWidget("Filter by Type", [this, &filterObjects] {
         FillWidth();

         // The second parameter is the label previewed before opening the combo.
         if (ImGui::BeginCombo("##filterByType", filterType_.c_str()))
         {
            for (const auto& item : filterObjects)
            {
               if (ImGui::Selectable(item.c_str()))
               {
                  filterType_ = item;
               }
            }
            ImGui::EndCombo();
         }
      });


      ImGui::BeginChild("Loaded Objects", {0, 200.0f * uiScale_}, true);

      auto const DisplayEntityByID = [this](Object::ID id) {
         const auto infoIt = objectsInfo_.find(id);
         if (infoIt == objectsInfo_.end())
         {
            return;
         }
         const auto& objectInfo = infoIt->second;

         if (ImGui::Selectable(objectInfo.description.c_str(), objectInfo.selected))
         {
            parent_.GetCamera().SetCameraAtPosition(currentLevel_->GetEntityPosition(id));
            parent_.HandleGameObjectClicked(id, false, true);

            // Don't make the UI jump
            setScrollTo_ = {};
         }

         if (setScrollTo_ == id)
         {
            // Scroll to make this widget visible
            ImGui::SetScrollHereY();
         }
      };
      if (filterGroup_ != "All")
      {
         if (const auto groupIt = groups_.find(filterGroup_); groupIt != groups_.end())
         {
            for (const auto& object : groupIt->second)
            {
               DisplayEntityByID(object);
            }
         }
         else
         {
            filterGroup_ = "All";
         }
      }
      else
      {
         if (filterType_ == "Object")
         {
            for (const auto& object : currentLevel_->GetObjects())
            {
               DisplayEntityByID(object.GetID());
            }
         }
         else if (filterType_ == "Enemy")
         {
            for (const auto& object : parent_.GetLevel().GetEnemies())
            {
               DisplayEntityByID(object.GetID());
            }
         }
         else if (filterType_ == "Player")
         {
            DisplayEntityByID(parent_.GetPlayer().GetID());
         }
         else if (filterType_ == "Emitter")
         {
            for (const auto& emitter : currentLevel_->GetEmitters())
            {
               DisplayEntityByID(emitter.GetID());
            }
         }
         else if (filterType_ == "All")
         {
            DisplayEntityByID(parent_.GetPlayer().GetID());
            for (const auto& object : parent_.GetLevel().GetEnemies())
            {
               DisplayEntityByID(object.GetID());
            }
            for (const auto& object : currentLevel_->GetObjects())
            {
               DisplayEntityByID(object.GetID());
            }
            for (const auto& emitter : currentLevel_->GetEmitters())
            {
               DisplayEntityByID(emitter.GetID());
            }
         }
      }


      ImGui::EndChild();

      if (ImGui::BeginTable("LevelTable", 3))
      {
         const auto totalWidth = ImGui::GetContentRegionAvail().x;

         ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthStretch, 0.35f * totalWidth);
         ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.55f * totalWidth);
         ImGui::TableSetupColumn("Button", ImGuiTableColumnFlags_WidthStretch, 0.10f * totalWidth);

         CreateActionRowLabel(
            "Search by ID",
            [] {
               FillWidth();
               ImGui::InputScalar("##searchByID", ImGuiDataType_U64, &searchID, nullptr, nullptr,
                                  nullptr, ImGuiInputTextFlags_EnterReturnsTrue);
            },
            [this] {
               if (ImGui::Button(ICON_FA_PLAY "##SearchByID")
                   && (currentlySelectedGameObject_ != searchID))

               {
                  auto const it = objectsInfo_.find(searchID);
                  if (it != objectsInfo_.end())
                  {
                     parent_.HandleObjectSelected(searchID, true);
                     parent_.GetCamera().SetCameraAtPosition(
                        parent_.GetLevel().GetEntityPosition(searchID));
                  }
               }
            });

         // NOLINTNEXTLINE
         static std::string newObjectType = "Object";

         CreateActionRowLabel(
            "Add",
            [] {
               const auto items = std::to_array< std::string >(
                  {"Enemy", "Player", "Object", "Light Emitter", "Sound Emitter",
                   "Regional Sound"});

               // The second parameter is the label previewed before opening the combo.
               FillWidth();
               if (ImGui::BeginCombo("##combo2", newObjectType.c_str()))
               {
                  for (const auto& item : items)
                  {
                     if (ImGui::Selectable(item.c_str()))
                     {
                        newObjectType = item;
                     }
                  }
                  ImGui::EndCombo();
               }
            },
            [this] {
               if (ImGui::Button(ICON_FA_PLAY "##AddObject"))
               {
                  parent_.AddToWorkQueue([this] {
                     const auto camPos = parent_.GetCamera().GetPosition();
                     if (newObjectType == "Light Emitter")
                     {
                        parent_.AddStandaloneEmitter(MakeDefaultStandaloneLightSpec(), camPos);
                     }
                     else if (newObjectType == "Sound Emitter")
                     {
                        parent_.AddStandaloneEmitter(MakeDefaultStandaloneSoundSpec(), camPos);
                     }
                     else if (newObjectType == "Regional Sound")
                     {
                        parent_.AddStandaloneEmitter(MakeDefaultRegionalMusicSpec(), camPos);
                     }
                     else
                     {
                        parent_.AddGameObject(Object::GetTypeFromString(newObjectType), camPos);
                     }
                  });
               }
            });
         ImGui::EndTable();
      }
   }

   BlankLine();
   ImGui::SetNextItemOpen(true);
   if (ImGui::CollapsingHeader("Groups") && ImGui::BeginTable("GroupsTable", 3))
   {
      const auto totalWidth = ImGui::GetContentRegionAvail().x;
      ImGui::TableSetupColumn("GroupName", ImGuiTableColumnFlags_WidthStretch, 0.80f * totalWidth);
      ImGui::TableSetupColumn("EditGroup", ImGuiTableColumnFlags_WidthStretch, 0.10f * totalWidth);
      ImGui::TableSetupColumn("DeleteGroup", ImGuiTableColumnFlags_WidthStretch,
                              0.10f * totalWidth);

      // NOLINTNEXTLINE
      for (uint32_t idx = 1; idx < groupNames_.size(); ++idx)
      {
         const auto isDefault = idx == 1;

         CreateActionRow(
            [this, idx] {
               const auto& groupName = groupNames_.at(idx);

               if (ImGui::Selectable(groupName.c_str(), selectedGroup_ == groupName))
               {
                  parent_.UnselectAll();
                  selectedGroup_ = groupName;

                  if (const auto groupIt = groups_.find(groupName);
                      groupIt != groups_.end() && !groupIt->second.empty())
                  {
                     const auto& objectsInGroup = groupIt->second;
                     for (const auto obj : objectsInGroup)
                     {
                        ObjectSelected(obj, true);
                     }

                     parent_.ChangeSelectedObjects(objectsInGroup);
                     commonGroup_ = {true, groupName};
                  }
               }
            },
            [this, idx, isDefault] {
               if (ImGui::Button(
                      fmt::format("{} ##ChangeGroupButton{}", ICON_FA_PENCIL, idx).c_str())
                   and !isDefault)
               {
                  groupNameToEdit_ = groupNames_.at(idx);
                  groupNameInput_ = groupNameToEdit_;
                  renameGroupPushed_ = true;
               }
            },
            [this, idx, isDefault] {
               ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1.0f, 0.0f, 0.0f, 1.0f});
               if (ImGui::Button(
                      fmt::format(" {} ##DeleteGroupButton{}", ICON_FA_XMARK, idx).c_str())
                   and !isDefault)
               {
                  DeleteGroup(groupNames_.at(idx));
               }
               ImGui::PopStyleColor(1);
            });
      }

      if (renameGroupPushed_)
      {
         EditGroup(groupNameToEdit_);
      }

      ImGui::EndTable();
   }

   BlankLine();
   RenderWeaponsCatalog();

   ImGui::SetNextItemOpen(true);
   if (ImGui::CollapsingHeader("Debug") && ImGui::BeginTable("DebugTable", 2))

   {
      const auto profileSnap = Profiler::GetLatestSnapshot();
      const auto& pm = profileSnap.metrics;
      CreateRow("FPS", fmt::format("{}", parent_.GetFramesLastSecond()));
      CreateRow("GPU Time", fmt::format("{:.2f}ms", static_cast< double >(pm.gpuTotalNs) * 1e-6));
      CreateRow("CPU Active",
                fmt::format("{:.2f}ms", static_cast< double >(pm.cpuActiveNs) * 1e-6));
      CreateRow("Sync / VSync",
                fmt::format("{:.2f}ms", static_cast< double >(pm.syncWaitNs) * 1e-6));
      CreateRow("Present Mode", Profiler::GetPresentModeName());
      CreateRow("Frame time",
                fmt::format("{:.2f}ms", parent_.GetFrameTime().GetMilliseconds().count()));
      CreateRow("UI update",
                fmt::format("{:.2f}ms", parent_.GetUpdateUITime().GetMilliseconds().count()));
      CreateRow("Render (total)",
                fmt::format("{:.2f}ms", parent_.GetRenderTime().GetMilliseconds().count()));
      CreateRow("UI Render", fmt::format("{:.2f}ms", uiRenderTime.GetMilliseconds().count()));
      CreateActionRowLabel("Profiler", [this] {
         if (ImGui::Button(IsProfilerWindowOpen() ? "Hide (F3)##ToggleProf"
                                                  : "Open (F3)##ToggleProf"))
         {
            ToggleProfilerWindow();
         }
      });
      CreateRow("Number of objects", fmt::format("{}", parent_.GetLevel().GetNumOfObjects()));
      const auto cameraPos = parent_.GetCamera().GetPosition();
      CreateRow("Camera Position", fmt::format("{}", static_cast< glm::vec2 >(cameraPos)));
      CreateRow("Camera Zoom", fmt::format("{:.1f}", parent_.GetCamera().GetZoomLevel()));

      CreateRow("Camera Rotation", fmt::format("{:.1f}", parent_.GetCamera().GetRotation()));

      const auto cursorPos = parent_.ScreenToGlobal(InputManager::GetMousePos());
      CreateRow("Cursor Position", fmt::format("{}", cursorPos));

      if (parent_.GetLevel().IsInLevelBoundaries(cursorPos))
      {
         auto& pathfinder = parent_.GetLevel().GetPathfinder();
         const auto& curNode = pathfinder.GetNodeFromPosition(cursorPos);
         CreateRow("Cursor on TileID", fmt::format("{}", curNode.nodeId_));
         CreateRow("Cursor on Coords",
                   fmt::format("({}, {})", curNode.tile_.first, curNode.tile_.second));
      }
      else
      {
         CreateRow("Cursor on TileID", "INVALID");
         CreateRow("Cursor on Coords", "INVALID");
      }


      ImGui::EndTable();
   }


   ImGui::End();
}

void
EditorGUI::RenderWeaponsCatalog()
{
   if (!ImGui::CollapsingHeader("Weapons"))
   {
      return;
   }

   const auto availableWeapons = GetAllAvailableWeapons();
   if (availableWeapons.empty())
   {
      ImGui::TextDisabled("No weapons registered.");
      return;
   }

   const bool selectionValid =
      std::ranges::any_of(availableWeapons, [this](WeaponType type) {
         return type == selectedWeaponCatalog_;
      });
   if (!selectionValid)
   {
      selectedWeaponCatalog_ = availableWeapons.front();
   }

   ImGui::BeginChild("WeaponsCatalogList", {0.0f, 90.0f * uiScale_}, true);
   for (const auto weaponType : availableWeapons)
   {
      const auto name = WeaponTypeToName(weaponType);
      if (ImGui::Selectable(name.c_str(), selectedWeaponCatalog_ == weaponType))
      {
         selectedWeaponCatalog_ = weaponType;
      }
   }
   ImGui::EndChild();

   const auto& spec = GetWeaponSpec(selectedWeaponCatalog_);
   if (ImGui::BeginTable("WeaponSpecsTable", 2, ImGuiTableFlags_RowBg))
   {
      const auto totalWidth = ImGui::GetContentRegionAvail().x;
      ImGui::TableSetupColumn("Stat", ImGuiTableColumnFlags_WidthStretch, 0.50f * totalWidth);
      ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.50f * totalWidth);

      const float roundsPerSecond =
         spec.fireInterval > 1e-4f ? (1.0f / spec.fireInterval) : 0.0f;

      CreateRow("Name", spec.name);
      CreateRow("Ammo Type", AmmoTypeToName(spec.ammoType));
      CreateRow("Fire Mode", (spec.fireMode == FireMode::AUTOMATIC) ? "Automatic" : "Semi-Auto");
      CreateRow("Damage", fmt::format("{}", spec.damage));
      CreateRow("Range", fmt::format("{:.0f}", spec.range));
      CreateRow("Rounds / Mag", fmt::format("{}", spec.magazineSize));
      CreateRow("Fire Rate", fmt::format("{:.1f} /s ({:.2f}s)", roundsPerSecond, spec.fireInterval));
      CreateRow("Reload Time", fmt::format("{:.2f}s", spec.reloadTime));
      CreateRow("Projectile Speed", fmt::format("{:.0f}", spec.projectileSpeed));
      CreateRow("Reserve (Start/Max)",
                fmt::format("{} / {}", spec.startingReserveAmmo, spec.maxReserveAmmo));
      CreateRow("Loot Ammo", fmt::format("+{}", spec.lootAmmoAward));

      ImGui::EndTable();
   }
}

} // namespace looper
