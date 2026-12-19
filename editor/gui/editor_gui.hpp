#pragma once

#include "input/input_listener.hpp"
#include "object.hpp"
#include "renderer/buffer.hpp"
#include "time/time_step.hpp"

#include <glm/glm.hpp>

#include <memory>
#include <span>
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
   RenderGroupSelectModifications();

   void
   RenderLightingControls(std::span< const Object::ID > objectIDs);

   void
   RenderSpriteAnimationControls(GameObject& gameObject);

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
   DeleteGroup(const std::string& groupName);

 private:
   static void
   PrepareResources();

   static void
   PreparePipeline();

   Editor& parent_;

   // EditorObjectWindow m_editorObjectWindow;
   Object::ID currentlySelectedGameObject_ = Object::INVALID_ID;
   std::shared_ptr< Level > currentLevel_ = {};
   time::TimeStep uiRenderTime = time::TimeStep{time::microseconds{}};

   glm::vec2 windowSize_ = {};
   float windowWidth_ = 0.0f;
   float toolsWindowHeight_ = 0.0f;
   float gameObjectWindowHeight_ = 0.0f;
   float levelWindowHeight_ = 0.0f;

   bool createPushed_ = false;
   bool exitPushed_ = false;
   bool profilerWindowOpen_ = false;
   bool profilerHideSyncWaits_ = false;
   bool startAnimationPointSelected_ = false;
   std::string profilerExportStatus_;

   struct ObjectInfo
   {
      std::string description = {};
      bool selected = {};
   };

   struct SelectedObjectInfo
   {
      Object::ID ID = {};
      bool collision = {};
      int32_t layer = {};
      std::string group = {};
   };

   // Data needed for loaded objects menu
   std::unordered_map< Object::ID, ObjectInfo > objectsInfo_ = {};
   Object::ID setScrollTo_ = Object::INVALID_ID;

   // Common properties
   std::pair< bool, int32_t > commonRenderLayer_ = {false, 0};
   std::pair< bool, bool > commonCollision_ = {false, false};
   std::pair< bool, std::string > commonGroup_ = {false, "Default"};

   std::vector< SelectedObjectInfo > selectedObjects_ = {};

   // Group data
   bool newGroupPushed_ = false;
   bool renameGroupPushed_ = false;
   std::unordered_map< std::string, std::vector< Object::ID > > groups_ = {};
   std::vector< std::string > groupNames_ = {"Create New", "Default"};
   std::string selectedGroup_ = "";
   std::string filterType_ = "All";
   std::string filterGroup_ = "All";

   friend class Editor;
};

} // namespace looper
