#pragma once

#include "application.hpp"
#include "core/config.hpp"
#include "editor_object.hpp"
#include "gizmo.hpp"
#include "gui/editor_gui.hpp"
#include "level.hpp"
#include "logger.hpp"
#include "object.hpp"
#include "path_animation_controller.hpp"
#include "player.hpp"
#include "utils/time/time_step.hpp"

#include <glm/matrix.hpp>
#include <optional>
#include <utility>

namespace looper {

class Player;
class Animatable;
struct AnimationPoint;

class Editor : public Application
{
 public:
   enum class ACTION
   {
      UNSELECT,
      REMOVE,
      NONE
   };
   Editor();
   explicit Editor(const DisplayConfig& display);
   ~Editor() override;
   Editor(const Editor&) = delete;
   Editor&
   operator=(const Editor&) = delete;
   Editor(Editor&&) = delete;
   Editor&
   operator=(Editor&&) = delete;

   // APPLICATION OVERRIDES
   void
   MainLoop() override;

   void
   SelectAnimationPoint(const AnimationPoint& node);

   void
   AddAnimationPoint(const glm::vec2& position);

   [[nodiscard]] glm::vec2
   GetWindowSize() const override;

   [[nodiscard]] const glm::mat4&
   GetProjection() const override;

   [[nodiscard]] const glm::mat4&
   GetViewMatrix() const override;

   [[nodiscard]] float
   GetZoomLevel() const override;

   void
   KeyCallback(KeyEvent& event) override;

   void
   MouseButtonCallback(MouseButtonEvent& event) override;

   void
   CursorPositionCallback(CursorPositionEvent& event) override;

   void
   MouseScrollCallback(MouseScrollEvent& event) override;

   void
   PrepareRender() override;

   void
   Render(VkCommandBuffer cmdBuffer) override;

   // EDITOR SPECIFIC FUNCTIONS
   void
   CreateLevel(const std::string& name, const glm::ivec2& size);

   void
   LoadLevel(const std::string& levelPath);

   void
   SaveLevel(const std::string& levelPath);

   void
   AddGameObject(ObjectType objectType, const glm::vec2& position);

   void
   AddStandaloneEmitter(const EmitterSpec& spec, const glm::vec2& position);

   void
   CopyGameObjects(const std::vector< Object::ID >& objectsToCopy);

   void
   AddObject(ObjectType objectType);

   void
   ToggleAnimateObject();

   void
   ToggleAnimateObject(Object::ID objectID);

   [[nodiscard]] std::optional< float >
   GetPreviewInitialRotation(Object::ID objectID) const
   {
      return pathAnimationController_.InitialRotation(objectID);
   }

   void
   ResetObjectAnimation(Object::ID objectID);

   void
   ResetAllObjectAnimations();

   void
   SetObjectAnimationTime(Object::ID objectID, time::milliseconds time);

   void
   OnObjectRotated(Object::ID objectID);

   [[nodiscard]] bool
   IsObjectAnimated() const;

   [[nodiscard]] bool
   IsObjectAnimated(Object::ID objectID) const;

   void
   PlayLevel();

   void
   LaunchGameLoop();

   void
   RenderNodes(bool render);

   void
   SetRenderAnimationPoints(bool render);

   void
   SetLockAnimationPoints(bool lock);

   void
   Update();

   void
   UpdateAnimationData(Object::ID object, bool updateStartLocation = false);

   [[nodiscard]] bool
   GetRenderNodes() const;

   void
   SetPreviewSpriteAnimations(bool preview);

   [[nodiscard]] bool
   GetPreviewSpriteAnimations() const;

   void
   SetPreviewPathAnimations(bool preview);

   [[nodiscard]] bool
   GetPreviewPathAnimations() const;

   void
   SetShowEmitters(bool show);

   [[nodiscard]] bool
   GetShowEmitters() const;

   void
   SetPreviewAudio(bool preview);

   [[nodiscard]] bool
   GetPreviewAudio() const;

   void
   SetPreviewFogOfWar(bool preview);

   [[nodiscard]] bool
   GetPreviewFogOfWar() const;

   void
   DrawGrid() const;

   void
   DrawBoundingBoxes();

   void
   SetGridData(bool render, int32_t cellSize);

   [[nodiscard]] std::pair< bool, int32_t >
   GetGridData() const;

   [[nodiscard]] time::TimeStep
   GetFrameTime() const;

   [[nodiscard]] time::TimeStep
   GetUpdateUITime() const;

   [[nodiscard]] time::TimeStep
   GetRenderTime() const;

   [[nodiscard]] std::pair< uint32_t, uint32_t >
   GetRenderOffsets() const;

   void
   HandleGameObjectClicked(Object::ID newSelectedGameObject, bool groupSelect,
                           bool fromGUI = false);

   void
   HandleObjectSelected(Object::ID objectID, bool fromGUI);

   [[nodiscard]] Object::ID
   GetSelectedEditorObject();

   [[nodiscard]] Object::ID
   GetSelectedGameObject() const;

   const std::vector< Object::ID >&
   GetSelectedObjects() const;

   void
   ChangeSelectedObjects(const std::vector< Object::ID >& newObjects);

   void
   HandleEditorObjectSelected(EditorObject& newSelectedEditorObject, bool fromGUI = false);

   void
   ActionOnObject(ACTION action, Object::ID object);

   void
   AddToWorkQueue(
      const WorkQueue::WorkUnit& work, const WorkQueue::Precondition& prec = [] { return true; });

   void
   Shutdown();

   bool
   IsAnyObjectSelected() const;

   int32_t
   GetRenderLayerToDraw() const;

   void
   SetRenderLayerToDraw(int32_t layer);

   EditorObject&
   GetEditorObjectRef(Object::ID object);

   EditorObject&
   GetEditorObjectRefByLinkedID(Object::ID linkedObjID);

   const std::string&
   GetLevelFileName() const;

   void
   UnselectAll();

 private:
   // [[nodiscard]] std::shared_ptr< EditorObject >
   // GetEditorObjectByID(Object::ID ID);

   void
   SetupRendererData() const;

   void
   DrawAnimationPoints();

   void
   SetVisibleAnimationPoints(const Animatable& animatable, bool visible);

   // void
   // DrawBoundingBoxes();

   [[nodiscard]] bool
   IsRunning() const override;

   void
   HandleMouseDrag(const glm::vec2& currentCursorPos, const glm::vec2& axis);

   void
   RotateLogic(const glm::vec2& currentCursorPos);

   void
   MoveLogic(const glm::vec2& axis);

   void
   ScaleLogic(const glm::vec2& currentCursorPos);

   void
   CheckIfObjectGotSelected(const glm::vec2& cursorPosition, bool groupSelect);

   std::vector< Object::ID >
   GetObjectsInArea(const std::array< glm::vec2, 4 >& area) const;

   void
   UnselectEditorObject(Object::ID object);

   void
   SelectGameObject(Object::ID newSelectedGameObject);

   void
   UnselectGameObject(Object::ID object);

   void
   ShowCursor(bool choice);

   void
   SetMouseOnObject();

   void
   FreeLevelData();

   static void
   RestoreDefaultSpriteClip(GameObject& gameObject);

   void
   RecalculateGizmoPos();

   std::string levelFileName_ = {};

   bool isRunning_ = true;
   bool levelLoaded_ = false;
   bool shouldUpdateRenderer_ = false;

   // Left and right mouse buttons
   bool LMBPressedLastUpdate_ = false;
   bool RMBPressedLastUpdate_ = false;

   bool mouseDrag_ = false;
   bool selectingObjects_ = false;
   bool clickedOnGizmo_ = false;

   glm::vec2 selectStartPos_ = {};
   std::array< glm::vec2, 4 > selectRect_ = {};
   std::vector< Object::ID > selectedObjects_ = {};
   std::vector< Object::ID > lastClickHits_ = {};

   glm::vec2 lastCursorPosition_ = {};

   // Handling game objects (which are visible in game)
   PathAnimationController pathAnimationController_ = {};
   bool movementOnGameObject_ = false;
   Object::ID currentSelectedGameObject_ = Object::INVALID_ID;

   std::vector< Object::ID > copiedGameObjects_ = {};

   // Handling of editor objects (drawable objects linked to object in game)
   bool movementOnEditorObject_ = false;
   bool editorObjectSelected_ = false;
   std::vector< EditorObject > pathfinderNodes_ = {};
   std::vector< EditorObject > animationPoints_ = {};
   Object::ID currentSelectedEditorObject_ = Object::INVALID_ID;

   bool renderPathfinderNodes_ = false;
   bool previewSpriteAnimations_ = false;
   bool showEmitters_ = true;
   bool previewAudio_ = false;
   bool previewFogOfWar_ = false;

   uint32_t numPathfinderNodes_ = {};

   bool drawGrid_ = false;
   int32_t gridCellSize_ = 128;
   int32_t renderLayerToDraw_ = -1;

   // constructed in initializer list
   EditorGUI gui_;

   bool playGame_ = false;
   time::TimeStep timeLastFrame_ = time::TimeStep{time::microseconds{}};
   time::TimeStep uiTime_ = time::TimeStep{time::microseconds{}};
   time::TimeStep renderTime_ = time::TimeStep{time::microseconds{}};

   Gizmo gizmo_ = {};
   bool gizmoActive_ = false;
};

} // namespace looper
