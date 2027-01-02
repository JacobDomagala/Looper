#pragma once

#include "editor_history.hpp"
#include "utils/profiler_ui.hpp"
#include "input/input_listener.hpp"
#include "object.hpp"
#include "renderer/buffer.hpp"
#include "time/time_step.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace looper {

class Editor;
class GameObject;
class EditorObject;
class GameObjectWindow;
class EditorObjectWindow;
class LevelWindow;
class Level;

class EditorGUI : public InputListener
{
 public:
   explicit EditorGUI(Editor& parent);

   void
   KeyCallback(KeyEvent& event) override;

   void
   CharCallback(CharEvent& event) override;

   void
   MouseButtonCallback(MouseButtonEvent& event) override;

   void
   CursorPositionCallback(CursorPositionEvent& event) override;

   void
   MouseScrollCallback(MouseScrollEvent& event) override;

   void
   WindowFocusCallback(WindowFocusEvent& event) override;

   void
   Init();

   static void
   Shutdown();

   void
   UpdateUI();

   void
   LevelLoaded(const std::shared_ptr< Level >& loadedLevel);

   void
   LevelUnloaded();

   void
   ObjectSelected(Object::ID ID, bool groupSelect);

   void
   ObjectUnselected(Object::ID ID);

   void
   ObjectUpdated(Object::ID ID);

   void
   ObjectDeleted(Object::ID ID);

   void
   ObjectAdded(Object::ID ID);

   static bool
   IsBlockingEvents();

   void
   UpdateBuffers();

   void
   Render(VkCommandBuffer commandBuffer);

   void
   SaveConfigFile() const;

   void
   LoadConfigFile();

   void
   ToggleProfilerWindow();

   [[nodiscard]] bool
   IsProfilerWindowOpen() const;

   [[nodiscard]] ObjectSnapshot
   CaptureObjectSnapshot(Object::ID id) const;

   void
   ApplyObjectSnapshot(const ObjectSnapshot& snapshot);

   void
   BeginObjectEdit(std::span< const Object::ID > objectIDs, std::string label,
                   bool fromGizmo = false, uint32_t widgetID = 0U);

   void
   CommitObjectEdit();

   void
   CancelPendingObjectEdit();

   [[nodiscard]] bool
   HasPendingObjectEdit() const;

   [[nodiscard]] bool
   HasPendingGizmoEdit() const;

   void
   RecordObjectEdit(std::vector< ObjectSnapshot > before, std::span< const Object::ID > afterIDs,
                    std::string label);

   void
   RecordCreatedObjects(std::span< const Object::ID > objectIDs, std::string label);

   void
   RecordDeletedObjects(std::vector< ObjectSnapshot > snapshots, std::string label);

   void
   RecordLevelLightingEdit(const renderer::LightingSettings& before,
                           const renderer::LightingSettings& after, std::string label);

   void
   RecordLevelFogOfWarEdit(const renderer::FogOfWarSettings& before,
                           const renderer::FogOfWarSettings& after, std::string label);

   void
   Undo();

   void
   Redo();

   [[nodiscard]] bool
   CanUndo() const;

   [[nodiscard]] bool
   CanRedo() const;

   [[nodiscard]] std::string_view
   GetUndoLabel() const;

   [[nodiscard]] std::string_view
   GetRedoLabel() const;

 private:
   void
   RenderMainPanel();

   void
   RenderLevelMenu();

   void
   RenderSelectedObjectsMenu();

   void
   RenderGameObjectMenu();

   void
   RenderGameObjectContent();

   void
   RenderStandaloneEmitterContent();

   void
   RenderAttachedEmittersControls(GameObject& gameObject);

   void
   RenderLightEmitterParamsControls(const char* idPrefix,
                                    std::span< const Object::ID > editTargets,
                                    const LightEmitterParams& initialParams,
                                    const std::function< void(const LightEmitterParams&) >& applyFn);

   void
   RenderSoundEmitterParamsControls(const char* idPrefix,
                                    std::span< const Object::ID > editTargets,
                                    const SoundEmitterParams& initialParams, bool showTrigger,
                                    const glm::vec2& previewWorldPos,
                                    const std::function< void(const SoundEmitterParams&) >& applyFn);

   void
   RenderEmitterRegionControls(const char* idPrefix, std::span< const Object::ID > editTargets,
                               const EmitterRegion& initialRegion,
                               const std::function< void(const EmitterRegion&) >& applyFn);

   void
   RenderGroupSelectModifications();

   void
   RenderLightingControls(std::span< const Object::ID > objectIDs);

   void
   RenderSpriteAnimationControls(GameObject& gameObject);

   void
   RenderInventoryControls(GameObject& gameObject);

   void
   RenderWeaponsCatalog();

   void
   RenderProfilerWindow();

   void
   RenderCreateNewLevelWindow();

   void
   RenderExitWindow();

   void
   RecalculateCommonProperties();

   void
   CreateNewGroup();

   void
   EditGroup(const std::string& oldName);

   void
   UpdateGroupForSelection(const std::string& groupName);

   void
   RenameGroup(const std::string& oldName, const std::string& newName);

   void
   ChangeGroups(std::vector< std::string > names, std::span< const Object::ID > ids,
                const std::string& destination, std::string label);

   void
   ApplyGroups(const GroupSnapshot& snapshot);

   void
   ReplayHistory(bool undo);

   void
   DeleteGroup(const std::string& groupName);

   [[nodiscard]] std::vector< ObjectSnapshot >
   CaptureObjects(std::span< const Object::ID > ids) const;

   void
   RestoreObjectFromSnapshot(const ObjectSnapshot& snapshot);

   void
   BeginWidgetEdit(std::span< const Object::ID > objectIDs, std::string_view label,
                   uint32_t widgetID);

   void
   FinishWidgetEditIfDiscrete();

   void
   FlushPendingUIEdits();

 private:
   static void
   PrepareResources(float uiScale, float framebufferScale);

   static void
   PreparePipeline();

   Editor& parent_;

   // EditorObjectWindow m_editorObjectWindow;
   Object::ID currentlySelectedGameObject_ = Object::INVALID_ID;
   std::shared_ptr< Level > currentLevel_ = {};
   time::TimeStep uiRenderTime = time::TimeStep{time::microseconds{}};

   glm::vec2 windowSize_ = {};
   float uiScale_ = 1.0f;
   float windowWidth_ = 0.0f;
   float toolsWindowHeight_ = 0.0f;
   float gameObjectWindowHeight_ = 0.0f;
   float levelWindowHeight_ = 0.0f;

   bool createPushed_ = false;
   bool exitPushed_ = false;
   ProfilerUiState profilerUi_ = {};
   bool startAnimationPointSelected_ = false;

   struct ObjectInfo
   {
      std::string description = {};
      bool selected = {};
   };

   struct SelectedObjectInfo
   {
      Object::ID ID = {};
      bool isEmitter = false;
      bool collision = {};
      bool blocksFov = false;
      int32_t layer = {};
      std::string group = {};
   };

   // Data needed for loaded objects menu
   std::unordered_map< Object::ID, ObjectInfo > objectsInfo_ = {};
   Object::ID setScrollTo_ = Object::INVALID_ID;

   // Common properties
   std::pair< bool, int32_t > commonRenderLayer_ = {false, 0};
   std::pair< bool, bool > commonCollision_ = {false, false};
   std::pair< bool, bool > commonBlocksFov_ = {false, false};
   std::pair< bool, std::string > commonGroup_ = {false, "Default"};

   std::vector< SelectedObjectInfo > selectedObjects_ = {};

   // Group data
   bool newGroupPushed_ = false;
   bool renameGroupPushed_ = false;
   std::string groupNameToEdit_;
   std::string groupNameInput_;
   GroupSnapshot::Members groups_;
   std::vector< std::string > groupNames_ = {"Create New", "Default"};
   std::string selectedGroup_ = "";
   std::string filterType_ = "All";
   std::string filterGroup_ = "All";
   WeaponType selectedWeaponCatalog_ = WeaponType::KESTREL;

   // Undo / Redo history & active edit transactions
   EditorHistory history_ = {};
   bool hasPendingEdit_ = false;
   bool pendingEditFromGizmo_ = false;
   uint32_t pendingEditWidgetID_ = 0U;
   std::string pendingEditLabel_ = {};
   std::vector< Object::ID > pendingEditIDs_ = {};
   std::vector< ObjectSnapshot > pendingBeforeObjects_ = {};

   bool hasPendingLightingEdit_ = false;
   uint32_t pendingLightingWidgetID_ = 0U;
   std::string pendingLightingLabel_ = {};
   renderer::LightingSettings pendingBeforeLighting_ = {};

   bool hasPendingFogOfWarEdit_ = false;
   uint32_t pendingFogOfWarWidgetID_ = 0U;
   std::string pendingFogOfWarLabel_;
   renderer::FogOfWarSettings pendingBeforeFogOfWar_ = {};

   // Callbacks wired by Editor (avoids exposing Editor internals to EditorGUI)
   std::function< void(Object::ID) > onRemoveAnimationPointEditorObjects_;
   std::function< void(Object::ID) > onAddAnimationPointEditorObjects_;
   std::function< void(Object::ID) > onDeleteObjectForHistory_;
   std::function< void(const std::vector< Object::ID >&) > onSelectRestoredObjects_;
   std::function< void() > onSyncGizmoAfterHistory_;

   friend class Editor;
};

} // namespace looper
