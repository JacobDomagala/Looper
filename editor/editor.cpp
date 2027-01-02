#include "editor.hpp"
#include "audio/audio_engine.hpp"
#include "enemy.hpp"
#include "game.hpp"
#include "input_manager.hpp"
#include "renderer/renderer.hpp"
#include "renderer/shader.hpp"
#include "renderer/sprite.hpp"
#include "renderer/vulkan_common.hpp"
#include "renderer/window/window.hpp"
#include "selection_picker.hpp"
#include "utils/file_manager.hpp"
#include "utils/profiler.hpp"
#include "utils/time/scoped_timer.hpp"
#include "utils/time/stopwatch.hpp"

#include <GLFW/glfw3.h>
#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <memory>
#include <numbers>
#include <set>
#include <string>
#include <thread>
#include <unordered_set>
#include <utility>

namespace looper {

Editor::Editor() : Editor(GetConfig().editorDisplay)
{
}

Editor::Editor(const DisplayConfig& display) : gui_(*this)
{
   Profiler::SetThreadName("Main");
   window_.Init(display, "Editor");

   InputManager::Init(window_.GetWindowHandle());

   renderer::Initialize(window_.GetWindowHandle(), renderer::ApplicationType::EDITOR);
   audio::AudioEngine::Initialize(GetConfig().audio);
   gui_.Init();

   gui_.onRemoveAnimationPointEditorObjects_ = [this](Object::ID parentID) {
      if (!currentLevel_ || !currentLevel_->HasObject(parentID)
          || Object::GetTypeFromID(parentID) == ObjectType::EMITTER)
      {
         return;
      }

      const auto& keypoints = currentLevel_->GetGameObjectRef(parentID).GetAnimationKeypoints();
      if (keypoints.empty())
      {
         return;
      }

      std::unordered_set< Object::ID > pointIDs;
      pointIDs.reserve(keypoints.size());
      std::ranges::transform(keypoints, std::inserter(pointIDs, pointIDs.end()),
                             &Object::GetID);

      for (auto it = animationPoints_.begin(); it != animationPoints_.end();)
      {
         if (pointIDs.contains(it->GetLinkedObjectID()))
         {
            if (currentSelectedEditorObject_ == it->GetID())
            {
               UnselectEditorObject(it->GetID());
            }
            it->GetSprite().ClearData();
            it = animationPoints_.erase(it);
         }
         else
         {
            ++it;
         }
      }
   };

   gui_.onAddAnimationPointEditorObjects_ = [this](Object::ID parentID) {
      if (!currentLevel_ || !currentLevel_->HasObject(parentID)
          || Object::GetTypeFromID(parentID) == ObjectType::EMITTER)
      {
         return;
      }

      const auto& gameObject = currentLevel_->GetGameObjectRef(parentID);
      const bool visible =
         gameObject.GetRenderAnimationSteps() && (currentSelectedGameObject_ == parentID);

      for (const auto& point : gameObject.GetAnimationKeypoints())
      {
         auto& editorObject = animationPoints_.emplace_back(this, point.m_end, glm::vec2(20, 20),
                                                            "NodeSprite.png", point.GetID());
         if (point.m_rotationMode != AnimationPoint::RotationMode::None)
         {
            editorObject.GetSprite().Rotate(point.m_rotation, renderer::RotationType::degrees);
         }
         editorObject.SetName(fmt::format("AnimationPoint{}", gameObject.GetName()));
         editorObject.SetVisible(visible);
         editorObject.Render();
      }
   };

   gui_.onDeleteObjectForHistory_ = [this](Object::ID id) {
      if (!currentLevel_ || !currentLevel_->HasObject(id)
          || Object::GetTypeFromID(id) == ObjectType::PLAYER)
      {
         return;
      }

      gui_.onRemoveAnimationPointEditorObjects_(id);
      pathAnimationController_.Remove(id);

      if (currentSelectedGameObject_ == id
          || stl::find(selectedObjects_, id) != selectedObjects_.end())
      {
         UnselectGameObject(id);
      }

      gui_.ObjectDeleted(id);
      currentLevel_->DeleteObject(id);
      shouldUpdateRenderer_ = true;
   };

   gui_.onSelectRestoredObjects_ = [this](const std::vector< Object::ID >& restoredIDs) {
      selectedObjects_ = restoredIDs;
      gizmoActive_ = !selectedObjects_.empty();
      if (gizmoActive_)
      {
         gizmo_.Show();
         RecalculateGizmoPos();
      }
   };

   gui_.onSyncGizmoAfterHistory_ = [this] {
      shouldUpdateRenderer_ = true;
      if (currentSelectedEditorObject_ != Object::INVALID_ID)
      {
         const auto& editorObj = GetEditorObjectRef(currentSelectedEditorObject_);
         gizmo_.Update(editorObj.GetCenteredPosition(), editorObj.GetSprite().GetRotation());
         gizmo_.Show();
         gizmoActive_ = true;
      }
      else if (!selectedObjects_.empty())
      {
         gizmoActive_ = true;
         gizmo_.Show();
         RecalculateGizmoPos();
      }
      else
      {
         gizmo_.Hide();
         gizmoActive_ = false;
      }
   };

   InputManager::RegisterForInput(window_.GetWindowHandle(), this);
}

Editor::~Editor()
{
   InputManager::UnregisterFromInput(window_.GetWindowHandle(), this);
   InputManager::UnregisterFromInput(window_.GetWindowHandle(), &gui_);
   FreeLevelData();
   EditorGUI::Shutdown();
   audio::AudioEngine::Shutdown();
   renderer::Shutdown();
}

void
Editor::ShowCursor(bool choice)
{
   window_.ShowCursor(choice);
}

void
Editor::KeyCallback(KeyEvent& event)
{
   if (event.action_ == GLFW_PRESS || event.action_ == GLFW_REPEAT)
   {
      const bool ctrlPressed =
         (static_cast< uint32_t >(event.mods_) & static_cast< uint32_t >(GLFW_MOD_CONTROL)) != 0U
         || InputManager::CheckKeyPressed(GLFW_KEY_LEFT_CONTROL)
         || InputManager::CheckKeyPressed(GLFW_KEY_RIGHT_CONTROL);
      const bool shiftPressed =
         (static_cast< uint32_t >(event.mods_) & static_cast< uint32_t >(GLFW_MOD_SHIFT)) != 0U
         || InputManager::CheckKeyPressed(GLFW_KEY_LEFT_SHIFT)
         || InputManager::CheckKeyPressed(GLFW_KEY_RIGHT_SHIFT);

      if (ctrlPressed && !playGame_ && levelLoaded_ && !ImGui::GetIO().WantTextInput)
      {
         if (event.key_ == GLFW_KEY_Z)
         {
            if (shiftPressed)
            {
               gui_.Redo();
            }
            else
            {
               gui_.Undo();
            }
            event.handled_ = true;
            return;
         }
         if (event.key_ == GLFW_KEY_Y)
         {
            gui_.Redo();
            event.handled_ = true;
            return;
         }
      }
   }

   if (event.action_ == GLFW_PRESS)
   {
      if (event.key_ == GLFW_KEY_F3)
      {
         gui_.ToggleProfilerWindow();
         event.handled_ = true;
         return;
      }

      if (gizmoActive_)
      {
         if (event.key_ == GLFW_KEY_T)
         {
            gizmo_.SwitchToTranslate();
         }
         if (event.key_ == GLFW_KEY_R)
         {
            gizmo_.SwitchToRotate();
         }
         if (event.key_ == GLFW_KEY_S)
         {
            gizmo_.SwitchToScale();
         }
      }

      if (IsAnyObjectSelected())
      {
         ACTION action = ACTION::NONE;

         if (event.key_ == GLFW_KEY_ESCAPE)
         {
            action = ACTION::UNSELECT;
         }
         if (event.key_ == GLFW_KEY_DELETE)
         {
            action = ACTION::REMOVE;
         }

         if (action != ACTION::NONE)
         {
            if (currentSelectedEditorObject_ != Object::INVALID_ID)
            {
               ActionOnObject(action, currentSelectedEditorObject_);
            }
            else if (action == ACTION::REMOVE)
            {
               std::vector< Object::ID > targets;
               if (currentSelectedGameObject_ != Object::INVALID_ID)
               {
                  targets.push_back(currentSelectedGameObject_);
               }
               else
               {
                  targets = selectedObjects_;
               }

               std::vector< ObjectSnapshot > deletedSnapshots;
               deletedSnapshots.reserve(targets.size());
               for (const auto id : targets)
               {
                  if (Object::GetTypeFromID(id) != ObjectType::PLAYER
                      && currentLevel_->HasObject(id))
                  {
                     ResetObjectAnimation(id);
                     deletedSnapshots.push_back(gui_.CaptureObjectSnapshot(id));
                  }
               }

               for (const auto id : targets)
               {
                  ActionOnObject(ACTION::REMOVE, id);
               }

               if (!deletedSnapshots.empty())
               {
                  std::string label =
                     deletedSnapshots.size() == 1U ? "Delete Object" : "Delete Objects";
                  gui_.RecordDeletedObjects(std::move(deletedSnapshots), std::move(label));
               }
            }
            else if (currentSelectedGameObject_ != Object::INVALID_ID)
            {
               ActionOnObject(action, currentSelectedGameObject_);
            }
            else
            {
               for (auto it = selectedObjects_.begin(); it < selectedObjects_.end();)
               {
                  ActionOnObject(action, *it);
                  // 'ActionOnObject' will delete an entry in 'selectedObjects_' we have to
                  // re-assign iterator here
                  it = selectedObjects_.begin();
               }
            }

            event.handled_ = true;
         }
      }
      else
      {
         if (event.key_ == GLFW_KEY_ESCAPE)
         {
            gui_.exitPushed_ = not gui_.exitPushed_;
            event.handled_ = true;
         }
      }
   }
   else if (event.action_ == GLFW_RELEASE)
   {
      if (InputManager::CheckKeyPressed(GLFW_KEY_LEFT_CONTROL))
      {
         if (event.key_ == GLFW_KEY_C)
         {
            copiedGameObjects_ = selectedObjects_;
            event.handled_ = true;
         }
         else if (event.key_ == GLFW_KEY_V)
         {
            CopyGameObjects(copiedGameObjects_);
            event.handled_ = true;
         }
      }
   }
}

void
Editor::MouseScrollCallback(MouseScrollEvent& event)
{
   if (!playGame_ && !EditorGUI::IsBlockingEvents() && levelLoaded_)
   {
      camera_.Zoom(static_cast< float >(event.xOffset_ + event.yOffset_));
      gizmo_.Zoom(static_cast< int32_t >(-event.yOffset_));

      event.handled_ = true;
   }
}

void
Editor::MouseButtonCallback(MouseButtonEvent& event)
{
   if (event.action_ == GLFW_RELEASE && event.button_ == GLFW_MOUSE_BUTTON_1
       && gui_.HasPendingGizmoEdit())
   {
      gui_.CommitObjectEdit();
      LMBPressedLastUpdate_ = false;
      clickedOnGizmo_ = false;
      ShowCursor(true);
   }

   if (playGame_ or EditorGUI::IsBlockingEvents() or not levelLoaded_)
   {
      return;
   }

   const auto mousePressed = event.action_ == GLFW_PRESS;
   const auto mouseReleased = event.action_ == GLFW_RELEASE;
   const auto isLeftButton = event.button_ == GLFW_MOUSE_BUTTON_1;
   const auto isRightButton = event.button_ == GLFW_MOUSE_BUTTON_2;
   LMBPressedLastUpdate_ = mousePressed and isLeftButton;
   RMBPressedLastUpdate_ = mousePressed and isRightButton;

   if (mousePressed && isLeftButton)
   {
      if (gizmoActive_)
      {
         gizmo_.CheckHovered(camera_.GetPosition(), ScreenToGlobal(InputManager::GetMousePos()));
      }
      clickedOnGizmo_ = gizmoActive_ && gizmo_.mouseOnGizmo_;
   }

   if (mouseReleased && isRightButton)
   {
      ShowCursor(true);
   }

   if (mouseReleased && isLeftButton && !mouseDrag_)
   {
      if (gizmoActive_)
      {
         gizmo_.CheckHovered(camera_.GetPosition(), ScreenToGlobal(InputManager::GetMousePos()));
      }

      if (!clickedOnGizmo_ && !(gizmoActive_ && gizmo_.mouseOnGizmo_))
      {
         CheckIfObjectGotSelected(InputManager::GetMousePos(),
                                  InputManager::CheckKeyPressed(GLFW_KEY_LEFT_CONTROL));
      }
      clickedOnGizmo_ = false;
   }
   else if (mouseReleased && isLeftButton
            && (movementOnEditorObject_ or movementOnGameObject_ or selectingObjects_))
   {
      clickedOnGizmo_ = false;
      if (movementOnGameObject_ or movementOnEditorObject_)
      {
         // Object movement finished
         ShowCursor(true);
         SetMouseOnObject();
      }

      movementOnEditorObject_ = false;
      movementOnGameObject_ = false;

      if (selectingObjects_)
      {
         const auto selectedObjects = GetObjectsInArea(selectRect_);

         if (not selectedObjects.empty())
         {
            lastClickHits_.clear();
            if (currentSelectedGameObject_ != Object::INVALID_ID)
            {
               ActionOnObject(ACTION::UNSELECT, currentSelectedGameObject_);
            }

            for (const auto& object : selectedObjects_)
            {
               gui_.ObjectUnselected(object);
            }


            selectedObjects_ = selectedObjects;
            auto const gizmoPos = currentLevel_->GetEntityPosition(selectedObjects_.front());
            glm::vec2 min = gizmoPos;
            glm::vec2 max = gizmoPos;

            for (const auto object : selectedObjects_)
            {
               gui_.ObjectSelected(object, true);
               const auto objectPos = currentLevel_->GetEntityPosition(object);

               min = glm::vec2{
                  glm::min(min.x, objectPos.x),
                  glm::min(min.y, objectPos.y),
               };

               max = glm::vec2{
                  glm::max(max.x, objectPos.x),
                  glm::max(max.y, objectPos.y),
               };
            }


            gizmoActive_ = true;
            gizmo_.Show();
            gizmo_.Update((min + max) / 2.0f,
                          selectedObjects_.size() == 1
                             ? currentLevel_->GetEntityRotation(selectedObjects_.front())
                             : 0.0f);

            // If we only selected single object, make it as main selected one
            if (selectedObjects_.size() == 1)
            {
               SelectGameObject(selectedObjects_.front());
            }
         }
         selectStartPos_ = glm::vec2{};
         selectRect_ = std::array< glm::vec2, 4 >{};
      }
      selectingObjects_ = false;
   }

   if (mouseReleased && isLeftButton)
   {
      clickedOnGizmo_ = false;
   }

   mouseDrag_ = false;
   event.handled_ = true;
}

void
Editor::CursorPositionCallback(CursorPositionEvent& event)
{
   if (!playGame_ && !EditorGUI::IsBlockingEvents() && levelLoaded_)
   {
      const auto currentCursorPosition = glm::vec2(event.xPos_, event.yPos_);

      if (RMBPressedLastUpdate_ or LMBPressedLastUpdate_)
      {
         HandleMouseDrag(currentCursorPosition, currentCursorPosition - lastCursorPosition_);
      }
      else
      {
         if (gizmoActive_)
         {
            gizmo_.CheckHovered(camera_.GetPosition(), ScreenToGlobal(currentCursorPosition));
         }

         ShowCursor(true);
      }

      lastCursorPosition_ = currentCursorPosition;
      event.handled_ = true;
   }
}

void
Editor::RotateLogic(const glm::vec2& currentCursorPos)
{
   // Calculate the value of cursor movement
   // For example:
   // - cursor was moved to the right then movementVector.x is positive, negative otherwise
   // - cursor was moved to the top of window then movementVector.y is positive, negative
   // otherwise
   const auto movementVector = currentCursorPos - lastCursorPosition_;

   // Compute the bigger factor (magnitute hence abs())
   // Go with `-movementVector.x` because it feels right
   const auto movementVal = std::abs(movementVector.x) > std::abs(movementVector.y)
                               ? -movementVector.x
                               : movementVector.y;

   constexpr auto maxRotationAngle = 0.02f;

   const auto angle = glm::clamp(movementVal, -maxRotationAngle, maxRotationAngle);


   // Editor objects selected have higher priority of movement
   // for example when animation point is selected and it's placed on top of game object
   if (currentSelectedEditorObject_ != Object::INVALID_ID)
   {
      auto& selectedEditorObject = GetEditorObjectRef(currentSelectedEditorObject_);
      selectedEditorObject.Rotate(-angle, true);
      gui_.ObjectUpdated(selectedEditorObject.GetLinkedObjectID());
   }
   else
   {
      for (const auto id : TransformTargets(currentSelectedGameObject_, selectedObjects_, false))
      {
         currentLevel_->RotateEntity(id, -angle, true);
         OnObjectRotated(id);
         gui_.ObjectUpdated(id);
      }
      RecalculateGizmoPos();
   }
}

void
Editor::MoveLogic(const glm::vec2& axis)
{
   auto moveBy = glm::vec3(axis, 0.0f);

   // By default we apply movement on both axis
   if (gizmo_.selectedPart_ == GizmoPart::vertical)
   {
      moveBy.x = 0.0f;
   }
   else if (gizmo_.selectedPart_ == GizmoPart::hotizontal)
   {
      moveBy.y = 0.0f;
   }

   // Editor objects selected have higher priority of movement
   // for example when animation point is selected and it's placed on top of game object
   if (currentSelectedEditorObject_ != Object::INVALID_ID)
   {
      auto& selectedEditorObject = GetEditorObjectRef(currentSelectedEditorObject_);

      selectedEditorObject.Move(camera_.ConvertToCameraVector(moveBy));
      gui_.ObjectUpdated(selectedEditorObject.GetLinkedObjectID());
   }
   else
   {
      for (const auto object : TransformTargets(currentSelectedGameObject_, selectedObjects_, false))
      {
         currentLevel_->MoveEntity(object, camera_.ConvertToCameraVector(moveBy));

         gui_.ObjectUpdated(object);

         if (Object::GetTypeFromID(object) != ObjectType::EMITTER)
         {
            UpdateAnimationData(object, true);
         }
      }
   }

   gizmo_.Move(camera_.ConvertToCameraVector(moveBy));
}

void
Editor::ScaleLogic(const glm::vec2& currentCursorPos)
{
   // Calculate the value of cursor movement
   // For example:
   // - cursor was moved to the right then movementVector.x is positive, negative otherwise
   // - cursor was moved to the top of window then movementVector.y is positive, negative
   // otherwise
   const auto movementVector = currentCursorPos - lastCursorPosition_;

   // Compute the bigger factor (magnitute hence abs())
   // Go with `-movementVector.x` because it feels right
   const auto movementVal =
      std::abs(movementVector.x) > std::abs(movementVector.y) ? movementVector.x : movementVector.y;

   constexpr auto maxVal = 1.0f;

   const auto value = glm::clamp(movementVal, -maxVal, maxVal);

   constexpr auto scaleFactor = 15.0f;
   auto scaleBy = glm::vec2{value, value} * scaleFactor;
   // By default we apply scaling on both axis
   if (gizmo_.selectedPart_ == GizmoPart::vertical)
   {
      scaleBy.x = 0.0f;
   }
   else if (gizmo_.selectedPart_ == GizmoPart::hotizontal)
   {
      scaleBy.y = 0.0f;
   }

   // Editor objects selected have higher priority
   // for example when animation point is selected and it's placed on top of game object
   if (currentSelectedEditorObject_ != Object::INVALID_ID)
   {
      auto& selectedEditorObject = GetEditorObjectRef(currentSelectedEditorObject_);

      selectedEditorObject.Scale(scaleBy, true);
   }
   else
   {
      for (const auto object : TransformTargets(currentSelectedGameObject_, selectedObjects_, true))
      {
         currentLevel_->ScaleEntity(object, scaleBy, true);
      }
   }
}

void
Editor::HandleMouseDrag(const glm::vec2& currentCursorPos, const glm::vec2& axis)
{
   if (LMBPressedLastUpdate_)
   {
      if (gizmo_.mouseOnGizmo_)
      {
         if (!gui_.HasPendingGizmoEdit())
         {
            std::string label = "Move ";
            if (gizmo_.currentState_ == GizmoState::rotate)
            {
               label = "Rotate ";
            }
            else if (gizmo_.currentState_ == GizmoState::scale)
            {
               label = "Scale ";
            }

            if (currentSelectedEditorObject_ != Object::INVALID_ID)
            {
               const auto linkedID =
                  GetEditorObjectRef(currentSelectedEditorObject_).GetLinkedObjectID();
               if (Object::GetTypeFromID(linkedID) == ObjectType::ANIMATION_POINT)
               {
                  const auto parentID =
                     dynamic_cast< const AnimationPoint& >(currentLevel_->GetObjectRef(linkedID))
                        .m_parent;
                  gui_.BeginObjectEdit({&parentID, 1}, label + "Animation Point", true);
               }
            }
            else
            {
               const auto targets = TransformTargets(currentSelectedGameObject_, selectedObjects_,
                                                     gizmo_.currentState_ == GizmoState::scale);
               gui_.BeginObjectEdit(targets, label + (targets.size() == 1U ? "Object" : "Objects"),
                                    true);
            }
         }

         ShowCursor(false);

         // Rotate camera (or currently selected Object)
         if (gizmo_.currentState_ == GizmoState::rotate)
         {
            RotateLogic(currentCursorPos);
         }
         // Move camera (or currently selected Object)
         else if (gizmo_.currentState_ == GizmoState::translate)
         {
            MoveLogic(axis);
         }
         else
         {
            ScaleLogic(currentCursorPos);
         }
      }
      else
      {
         const auto globalPos = ScreenToGlobal(currentCursorPos);

         // Initial mouse drag on selection
         if (selectStartPos_ == glm::vec2{})
         {
            selectingObjects_ = true;
            selectStartPos_ = globalPos;
         }

         const auto minVal = glm::vec2(glm::min(selectStartPos_.x, globalPos.x),
                                       glm::min(selectStartPos_.y, globalPos.y));
         const auto maxVal = glm::vec2(glm::max(selectStartPos_.x, globalPos.x),
                                       glm::max(selectStartPos_.y, globalPos.y));

         selectRect_.at(0) = glm::vec2{minVal.x, maxVal.y};
         selectRect_.at(1) = maxVal;
         selectRect_.at(2) = glm::vec2{maxVal.x, minVal.y};
         selectRect_.at(3) = minVal;
      }
   }
   else if (RMBPressedLastUpdate_)
   {
      ShowCursor(false);
      glm::vec2 panDelta = currentCursorPos - lastCursorPosition_;
      const auto windowSize = GetWindowSize();
      const auto viewSize = camera_.GetViewSize();
      if (windowSize.x > 0.0f && windowSize.y > 0.0f && viewSize.x > 0.0f && viewSize.y > 0.0f)
      {
         panDelta *= (viewSize / windowSize);
      }
      camera_.Move(glm::vec3{panDelta, 0.0f});
   }

   mouseDrag_ = true;
}

void
Editor::SetMouseOnObject()
{
   if (mouseDrag_)
   {
      if (movementOnEditorObject_ and currentSelectedEditorObject_ != Object::INVALID_ID)
      {
         const auto& selectedEditorObject = GetEditorObjectRef(currentSelectedEditorObject_);
         InputManager::SetMousePos(selectedEditorObject.GetScreenPositionPixels());
      }
      else if (movementOnGameObject_ and currentSelectedGameObject_ != Object::INVALID_ID)
      {
         InputManager::SetMousePos(
            GlobalToScreen(currentLevel_->GetEntityPosition(currentSelectedGameObject_)));
      }
   }
}

void
Editor::HandleGameObjectClicked(Object::ID newSelectedGameObject, bool groupSelect, bool fromGUI)
{
   if (fromGUI)
   {
      lastClickHits_.clear();
   }

   if (currentSelectedEditorObject_ != Object::INVALID_ID)
   {
      UnselectEditorObject(currentSelectedEditorObject_);
   }

   const auto objectAlreadySelected =
      stl::find(selectedObjects_, newSelectedGameObject) != selectedObjects_.end();
   const auto mainSelectedObject = currentSelectedGameObject_ == newSelectedGameObject;

   if (mainSelectedObject and groupSelect)
   {
      UnselectGameObject(newSelectedGameObject);
   }
   else if (objectAlreadySelected)
   {
      if (groupSelect)
      {
         UnselectGameObject(newSelectedGameObject);
      }
      else
      {
         SelectGameObject(newSelectedGameObject);
      }
   }
   else
   {
      if (not groupSelect)
      {
         UnselectAll();
         SelectGameObject(newSelectedGameObject);
      }

      selectedObjects_.push_back(newSelectedGameObject);
      if (groupSelect)
      {
         gui_.ObjectSelected(newSelectedGameObject, groupSelect);
      }
   }

   movementOnGameObject_ = !fromGUI;
}

void
Editor::HandleObjectSelected(Object::ID objectID, bool fromGUI)
{
   switch (Object::GetTypeFromID(objectID))
   {
      case ObjectType::ANIMATION_POINT: {
         auto const it = stl::find_if(animationPoints_, [objectID](const auto& point) {
            return point.GetLinkedObjectID() == objectID;
         });

         if (it != animationPoints_.end())
         {
            HandleEditorObjectSelected(*it, fromGUI);
         }
      }
      break;

      case ObjectType::ENEMY:
      case ObjectType::OBJECT:
      case ObjectType::PLAYER:
      case ObjectType::EMITTER: {
         HandleGameObjectClicked(objectID, false, fromGUI);
      }
      break;

      default: {
      }
   }
}

Object::ID
Editor::GetSelectedEditorObject()
{
   Object::ID selected = Object::INVALID_ID;

   if (currentSelectedEditorObject_ != Object::INVALID_ID)
   {
      selected = GetEditorObjectRef(currentSelectedEditorObject_).GetLinkedObjectID();
   }

   return selected;
}

Object::ID
Editor::GetSelectedGameObject() const
{
   Object::ID selected = Object::INVALID_ID;

   if (currentSelectedGameObject_ != Object::INVALID_ID)
   {
      selected = currentSelectedGameObject_;
   }

   return selected;
}

const std::vector< Object::ID >&
Editor::GetSelectedObjects() const
{
   return selectedObjects_;
}

void
Editor::ChangeSelectedObjects(const std::vector< Object::ID >& newObjects)
{
   selectedObjects_ = newObjects;
   gizmoActive_ = true;
   gizmo_.Show();
   RecalculateGizmoPos();

   camera_.SetCameraAtPosition(gizmo_.Position());
}

void
Editor::SelectGameObject(Object::ID newSelectedGameObject)
{
   if (currentSelectedGameObject_ != Object::INVALID_ID
       && Object::GetTypeFromID(currentSelectedGameObject_) != ObjectType::EMITTER)
   {
      currentLevel_->GetGameObjectRef(currentSelectedGameObject_)
         .SetColor({1.0f, 1.0f, 1.0f, 1.0f});
   }

   currentSelectedGameObject_ = newSelectedGameObject;
   gui_.ObjectSelected(currentSelectedGameObject_, false);

   if (Object::GetTypeFromID(newSelectedGameObject) != ObjectType::EMITTER)
   {
      // Make sure to render animation points if needed
      auto& gameObject = currentLevel_->GetGameObjectRef(newSelectedGameObject);
      gameObject.SetColor({0.6f, 0.0f, 0.0f, 0.8f});
      const auto* animatable = dynamic_cast< Animatable* >(&gameObject);

      if (animatable and animatable->GetRenderAnimationSteps())
      {
         SetRenderAnimationPoints(true);
      }
   }

   gizmo_.Update(currentLevel_->GetEntityPosition(newSelectedGameObject),
                 currentLevel_->GetEntityRotation(newSelectedGameObject));
   gizmo_.Show();
   gizmoActive_ = true;
}

void
Editor::SetVisibleAnimationPoints(const Animatable& animatable, bool visible)
{
   const auto& animationPoints = animatable.GetAnimationKeypoints();

   for (const auto& animationPoint : animationPoints)
   {
      auto const it = std::ranges::find_if(animationPoints_, [&animationPoint](auto& editorObject) {
         return editorObject.GetLinkedObjectID() == animationPoint.GetID();
      });

      if (it != animationPoints_.end())
      {
         it->SetVisible(visible);
      }
   }
}

void
Editor::RecalculateGizmoPos()
{
   if (selectedObjects_.empty())
   {
      return;
   }

   auto const gizmoPos = currentLevel_->GetEntityPosition(selectedObjects_.front());
   glm::vec2 min = gizmoPos;
   glm::vec2 max = gizmoPos;

   for (uint32_t idx = 1; idx < selectedObjects_.size(); ++idx)
   {
      const auto objectPos = currentLevel_->GetEntityPosition(selectedObjects_.at(idx));
      min = glm::vec2{
         glm::min(min.x, objectPos.x),
         glm::min(min.y, objectPos.y),
      };

      max = glm::vec2{
         glm::max(max.x, objectPos.x),
         glm::max(max.y, objectPos.y),
      };
   }

   gizmo_.Update((min + max) / 2.0f,
                 selectedObjects_.size() == 1
                    ? currentLevel_->GetEntityRotation(selectedObjects_.front())
                    : 0.0f);
}

void
Editor::UnselectGameObject(Object::ID object)
{
   movementOnGameObject_ = false;

   gui_.ObjectUnselected(object);

   if (Object::GetTypeFromID(object) != ObjectType::EMITTER)
   {
      const auto* animatable = dynamic_cast< Animatable* >(&currentLevel_->GetObjectRef(object));

      if (animatable and animatable->GetRenderAnimationSteps())
      {
         SetVisibleAnimationPoints(*animatable, false);
      }

      if (currentSelectedGameObject_ == object)
      {
         currentLevel_->GetGameObjectRef(object).SetColor({1.0f, 1.0f, 1.0f, 1.0f});
      }
   }
   RemoveFromSelection(object, currentSelectedGameObject_, selectedObjects_);

   if (selectedObjects_.empty())
   {
      gizmo_.Hide();
      gizmoActive_ = false;
   }
   else if (currentSelectedGameObject_ == Object::INVALID_ID)
   {
      RecalculateGizmoPos();
   }
}

void
Editor::UnselectAll()
{
   if (currentSelectedEditorObject_ != Object::INVALID_ID)
   {
      UnselectEditorObject(currentSelectedEditorObject_);
   }

   for (const auto object : selectedObjects_)
   {
      gui_.ObjectUnselected(object);
   }
   selectedObjects_.clear();

   if (currentSelectedGameObject_ != Object::INVALID_ID)
   {
      UnselectGameObject(currentSelectedGameObject_);
   }
}

void
Editor::HandleEditorObjectSelected(EditorObject& newSelectedEditorObject, bool fromGUI)
{
   lastClickHits_.clear();
   if (editorObjectSelected_ && (newSelectedEditorObject.GetID() != currentSelectedEditorObject_))
   {
      UnselectEditorObject(currentSelectedEditorObject_);
   }

   currentSelectedEditorObject_ = newSelectedEditorObject.GetID();
   editorObjectSelected_ = true;
   movementOnEditorObject_ = !fromGUI;

   newSelectedEditorObject.SetObjectSelected();

   const auto& editorObj = GetEditorObjectRef(currentSelectedEditorObject_);
   gizmo_.Update(editorObj.GetCenteredPosition(), editorObj.GetSprite().GetRotation());
   gizmo_.Show();
   gizmoActive_ = true;
}

EditorObject&
Editor::GetEditorObjectRef(Object::ID object)
{
   auto const animationPointIt = stl::find_if(animationPoints_, [object](const auto& editorObject) {
      return editorObject.GetID() == object;
   });

   utils::Assert(
      animationPointIt != animationPoints_.end(),
      fmt::format("GetEditorObjectRef didn't find any EditorObject for given ID. Type of Object is "
                  "{} with ID = {}\n",
                  Object::GetTypeString(object), object));

   return *animationPointIt;
}

EditorObject&
Editor::GetEditorObjectRefByLinkedID(Object::ID linkedObjID)
{
   auto const animationPointIt =
      stl::find_if(animationPoints_, [linkedObjID](const auto& editorObject) {
         return editorObject.GetLinkedObjectID() == linkedObjID;
      });

   return *animationPointIt;
}

const std::string&
Editor::GetLevelFileName() const
{
   return levelFileName_;
}

void
Editor::UnselectEditorObject(Object::ID object)
{
   editorObjectSelected_ = false;
   movementOnEditorObject_ = false;

   auto& editorObject = GetEditorObjectRef(object);
   editorObject.SetObjectUnselected();

   currentSelectedEditorObject_ = Object::INVALID_ID;

   gizmo_.Hide();
   gizmoActive_ = false;
}

void
Editor::CheckIfObjectGotSelected(const glm::vec2& cursorPosition, bool groupSelect)
{
   auto const newSelectedEditorObject =
      stl::find_if(animationPoints_, [cursorPosition](auto& object) {
         return object.IsVisible() && object.CheckIfCollidedScreenPosion(cursorPosition);
      });

   if (newSelectedEditorObject != animationPoints_.end())
   {
      HandleEditorObjectSelected(*newSelectedEditorObject);
   }
   else
   {
      const auto hits = currentLevel_->GetGameObjectsOnLocationAndLayer(
         cursorPosition, renderLayerToDraw_, showEmitters_);
      const auto activeSelection =
         (selectedObjects_.size() == 1U) ? currentSelectedGameObject_ : Object::INVALID_ID;
      const auto newSelectedObject =
         SelectNextPickCandidate(hits, activeSelection, lastClickHits_, groupSelect);

      if (newSelectedObject != Object::INVALID_ID)
      {
         HandleGameObjectClicked(newSelectedObject, groupSelect, false);
      }
   }
}

std::vector< Object::ID >
Editor::GetObjectsInArea(const std::array< glm::vec2, 4 >& area) const
{
   std::set< Object::ID > objectsList = {};

   if (glm::length(area.at(1) - area.at(3))
       < static_cast< float >(currentLevel_->GetTileSize()) / 2.0f)
   {
      return {};
   }

   const auto tiles = currentLevel_->GetTilesFromRectangle(area);
   auto& pathfinder = currentLevel_->GetPathfinder();

   for (const auto& tile : tiles)
   {
      const auto& objectsOnNode = pathfinder.GetNodeFromTile(tile).objectsOnThisNode_;

      if (renderLayerToDraw_ != -1)
      {
         for (const auto& object : objectsOnNode)
         {
            const auto& gameObject = currentLevel_->GetGameObjectRef(object);
            if (gameObject.GetSprite().GetRenderInfo().layer == renderLayerToDraw_)
            {
               objectsList.insert(object);
            }
         }
      }
      else
      {
         objectsList.insert(objectsOnNode.begin(), objectsOnNode.end());
      }
   }

   // Include standalone emitters whose center falls within the selection marquee.
   if (showEmitters_ && (renderLayerToDraw_ == -1 || renderLayerToDraw_ == 0))
   {
      glm::vec2 rectMin = area.at(0);
      glm::vec2 rectMax = area.at(0);
      for (size_t i = 1; i < area.size(); ++i)
      {
         rectMin = glm::min(rectMin, area.at(i));
         rectMax = glm::max(rectMax, area.at(i));
      }
      for (const auto& emitter : currentLevel_->GetEmitters())
      {
         const auto pos = emitter.GetPosition();
         if (pos.x >= rectMin.x && pos.x <= rectMax.x && pos.y >= rectMin.y && pos.y <= rectMax.y)
         {
            objectsList.insert(emitter.GetID());
         }
      }
   }

   return {objectsList.begin(), objectsList.end()};
}

int32_t
Editor::GetRenderLayerToDraw() const
{
   return renderLayerToDraw_;
}

void
Editor::SetRenderLayerToDraw(int32_t layer)
{
   renderLayerToDraw_ = layer;
}

void
Editor::SetupRendererData() const
{
   renderer::RecreateQuadPipeline();

   DrawGrid();
   renderer::CreateLinePipeline();
   renderer::SetupLineData();
   renderer::UpdateLineData();
}


void
Editor::AddAnimationPoint(const glm::vec2& position)
{
   GetCamera().SetCameraAtPosition(position);
   AddObject(ObjectType::ANIMATION_POINT);
   SetRenderAnimationPoints(true);
}

void
Editor::SelectAnimationPoint(const AnimationPoint& node)
{
   GetCamera().SetCameraAtPosition(node.m_end);
   HandleObjectSelected(node.GetID(), true);
   SetRenderAnimationPoints(true);
}

void
Editor::AddToWorkQueue(const WorkQueue::WorkUnit& work, const WorkQueue::Precondition& prec)
{
   workQueue_.PushWorkUnit(prec, work);
}

bool
Editor::IsAnyObjectSelected() const
{
   return editorObjectSelected_ or currentSelectedEditorObject_ != Object::INVALID_ID
          or currentSelectedGameObject_ != Object::INVALID_ID or not selectedObjects_.empty();
}

void
Editor::ActionOnObject(Editor::ACTION action, Object::ID object)
{
   switch (action)
   {
      case ACTION::UNSELECT:

         if (Object::GetTypeFromID(object) == ObjectType::EDITOR_OBJECT)
         {
            UnselectEditorObject(object);
         }
         else
         {
            UnselectGameObject(object);
         }
         break;

      case ACTION::REMOVE: {
         auto const removeEditorObject = [this](Object::ID object) {
            auto& currentySelectedObj = GetEditorObjectRef(object);
            const auto linkedObjectID = currentySelectedObj.GetLinkedObjectID();
            Object::ID parentObjectID = Object::INVALID_ID;
            ObjectSnapshot beforeParentSnapshot;
            bool hasBeforeSnapshot = false;
            if (Object::GetTypeFromID(linkedObjectID) == ObjectType::ANIMATION_POINT)
            {
               const auto& animationPoint =
                  dynamic_cast< const AnimationPoint& >(currentLevel_->GetObjectRef(linkedObjectID));
               parentObjectID = animationPoint.m_parent;
               if (parentObjectID != Object::INVALID_ID && currentLevel_->HasObject(parentObjectID))
               {
                  ResetObjectAnimation(parentObjectID);
                  beforeParentSnapshot = gui_.CaptureObjectSnapshot(parentObjectID);
                  hasBeforeSnapshot = true;
               }
            }

            if (currentSelectedEditorObject_ == object)
            {
               UnselectEditorObject(object);
            }

            gui_.ObjectDeleted(linkedObjectID);
            currentySelectedObj.DeleteLinkedObject();

            if (Object::GetTypeFromID(linkedObjectID) == ObjectType::ANIMATION_POINT)
            {
               auto const animationIt =
                  stl::find_if(animationPoints_, [object](const auto& animationPoint) {
                     return animationPoint.GetID() == object;
                  });
               animationIt->GetSprite().ClearData();
               animationPoints_.erase(animationIt);

               if (parentObjectID != Object::INVALID_ID)
               {
                  ResetObjectAnimation(parentObjectID);
                  if (hasBeforeSnapshot)
                  {
                     gui_.RecordObjectEdit({beforeParentSnapshot}, {&parentObjectID, 1},
                                           "Delete Animation Point");
                  }
               }
            }
         };
         if (Object::GetTypeFromID(object) == ObjectType::EDITOR_OBJECT)
         {
            removeEditorObject(object);
         }
         else if (Object::GetTypeFromID(object) == ObjectType::ANIMATION_POINT)
         {
            removeEditorObject(GetEditorObjectRefByLinkedID(object).GetID());
         }
         else
         {
            if (Object::GetTypeFromID(object) == ObjectType::PLAYER)
            {
               UnselectGameObject(object);
               break;
            }
            if (gui_.onRemoveAnimationPointEditorObjects_)
            {
               gui_.onRemoveAnimationPointEditorObjects_(object);
            }
            pathAnimationController_.Remove(object);
            UnselectGameObject(object);
            gui_.ObjectDeleted(object);

            currentLevel_->DeleteObject(object);
         }
      }
      break;
      default: {
      }
   }
}

void
Editor::PrepareRender()
{
   if (levelLoaded_)
   {
      currentLevel_->GetSprite().Render();

      DrawAnimationPoints();

      currentLevel_->RenderGameObjects();

      gizmo_.Render();
   }
}

void
Editor::Render(VkCommandBuffer cmdBuffer)
{
   auto& renderData = renderer::GetRenderData();
   if (levelLoaded_)
   {
      {
         const renderer::GpuProfiler::ScopedPass spritesPass(
            &renderData.gpuProfiler, cmdBuffer, renderer::Data::currentFrame_, "Scene Sprites");
         vkCmdBindPipeline(cmdBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, renderData.pipeline);

         auto offsets = std::to_array< const VkDeviceSize >({0});
         vkCmdBindDescriptorSets(cmdBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                 renderData.pipelineLayout, 0, 1,
                                 &renderData.descriptorSets.at(renderer::Data::currentFrame_), 0,
                                 nullptr);

         const auto renderAllLayers = renderLayerToDraw_ == -1;
         for (const uint32_t layer : renderer::LAYER_DRAW_ORDER)
         {
            const auto idx = static_cast< size_t >(layer);
            const auto& numObjects = renderData.numMeshes.at(idx);

            const auto renderThisLayer =
               (renderAllLayers or layer == 0U) ? true : std::cmp_equal(renderLayerToDraw_, layer);

            if (numObjects == 0 or !renderThisLayer)
            {
               continue;
            }

            vkCmdBindVertexBuffers(cmdBuffer, 0, 1, &renderData.vertexBuffer.at(idx).buffer_,
                                   offsets.data());

            vkCmdBindIndexBuffer(cmdBuffer, renderData.indexBuffer.at(idx).buffer_, 0,
                                 VK_INDEX_TYPE_UINT32);

            vkCmdDrawIndexed(cmdBuffer, numObjects * renderer::INDICES_PER_SPRITE, 1, 0, 0, 0);
         }
      }

      // DRAW LINES
      {
         const renderer::GpuProfiler::ScopedPass linesPass(
            &renderData.gpuProfiler, cmdBuffer, renderer::Data::currentFrame_, "Editor Lines");
         auto offsets = std::to_array< const VkDeviceSize >({0});
         vkCmdBindPipeline(cmdBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                           renderer::EditorData::linePipeline_);

         vkCmdBindVertexBuffers(cmdBuffer, 0, 1, &renderer::EditorData::lineVertexBuffer.buffer_,
                                offsets.data());

         vkCmdBindIndexBuffer(cmdBuffer, renderer::EditorData::lineIndexBuffer.buffer_, 0,
                              VK_INDEX_TYPE_UINT32);

         renderer::LineShader::PushConstants linePushConstants = {};
         linePushConstants.viewProj = renderData.projMat * renderData.viewMat;
         linePushConstants.color = glm::vec4(0.4f, 0.5f, 0.6f, static_cast< float >(drawGrid_));

         vkCmdPushConstants(cmdBuffer, renderer::EditorData::linePipelineLayout_,
                            renderer::LineShader::SHADER_STAGE_FLAGS, 0,
                            sizeof(renderer::LineShader::PushConstants), &linePushConstants);

         vkCmdDrawIndexed(cmdBuffer,
                          renderer::EditorData::numGridLines * renderer::INDICES_PER_LINE, 1, 0, 0,
                          0);

         // DYNAMIC LINES
         linePushConstants.color = glm::vec4(0.5f, 0.0f, 0.0f, 1.0f);
         vkCmdPushConstants(cmdBuffer, renderer::EditorData::linePipelineLayout_,
                            renderer::LineShader::SHADER_STAGE_FLAGS, 0,
                            sizeof(renderer::LineShader::PushConstants), &linePushConstants);
         vkCmdDrawIndexed(cmdBuffer, renderer::EditorData::curDynLineIdx, 1,
                          renderer::EditorData::numGridLines * renderer::INDICES_PER_LINE, 0, 0);
      }
   }

   {
      const renderer::GpuProfiler::ScopedPass uiPass(
         &renderData.gpuProfiler, cmdBuffer, renderer::Data::currentFrame_, "ImGui UI");
      gui_.Render(cmdBuffer);
   }
}

void
Editor::DrawAnimationPoints()
{
   for (auto& point : animationPoints_)
   {
      point.Render();
   }

   if (currentSelectedGameObject_ != Object::INVALID_ID)
   {
      auto& baseObject = currentLevel_->GetObjectRef(currentSelectedGameObject_);
      const auto* animatable = dynamic_cast< const Animatable* >(&baseObject);

      if (animatable != nullptr && animatable->GetRenderAnimationSteps())
      {
         const auto& keypoints = animatable->GetAnimationKeypoints();
         glm::vec2 lineStart = animatable->GetAnimationStartLocation();
         float lastHeading = animatable->GetAnimationStartRotation().value_or(0.0f);

         constexpr float kArrowLength = 36.0f;
         constexpr float kArrowHeadLength = 10.0f;
         constexpr float kArrowHeadAngle = 2.6179939f; // 150 degrees

         auto const drawHeadingArrow = [](const glm::vec2& origin, float targetHeading) {
            const glm::vec2 dir(std::cos(targetHeading), std::sin(targetHeading));
            const glm::vec2 tip = origin + (dir * kArrowLength);
            const glm::vec2 wing1 =
               tip
               + (glm::vec2(std::cos(targetHeading + kArrowHeadAngle),
                            std::sin(targetHeading + kArrowHeadAngle))
                  * kArrowHeadLength);
            const glm::vec2 wing2 =
               tip
               + (glm::vec2(std::cos(targetHeading - kArrowHeadAngle),
                            std::sin(targetHeading - kArrowHeadAngle))
                  * kArrowHeadLength);

            renderer::DrawDynamicLine(origin, tip);
            renderer::DrawDynamicLine(tip, wing1);
            renderer::DrawDynamicLine(tip, wing2);
         };

         const auto& startPoint = animatable->GetStartAnimationPoint();
         if (startPoint.m_rotationMode != AnimationPoint::RotationMode::None)
         {
            const float targetHeading =
               (startPoint.m_rotationMode == AnimationPoint::RotationMode::Relative)
                  ? (lastHeading + glm::radians(startPoint.m_rotation))
                  : glm::radians(startPoint.m_rotation);
            drawHeadingArrow(lineStart, targetHeading);
            lastHeading = targetHeading;
         }

         for (const auto& kp : keypoints)
         {
            renderer::DrawDynamicLine(lineStart, kp.m_end);

            const glm::vec2 travelVec = kp.m_end - lineStart;
            if (glm::length(travelVec) > 1e-4f)
            {
               lastHeading = glm::atan(travelVec.y, travelVec.x);
            }

            if (kp.m_rotationMode != AnimationPoint::RotationMode::None)
            {
               const float targetHeading =
                  (kp.m_rotationMode == AnimationPoint::RotationMode::Relative)
                     ? (lastHeading + glm::radians(kp.m_rotation))
                     : glm::radians(kp.m_rotation);
               drawHeadingArrow(kp.m_end, targetHeading);
               lastHeading = targetHeading;
            }

            lineStart = kp.m_end;
         }
      }
   }

   renderer::UpdateLineData(renderer::EditorData::numGridLines);
}

void
Editor::DrawBoundingBoxes()
{
   auto const drawRect = [](const std::array< glm::vec2, 4 >& rect) {
      renderer::DrawDynamicLine(rect.at(0), rect.at(1));
      renderer::DrawDynamicLine(rect.at(1), rect.at(2));
      renderer::DrawDynamicLine(rect.at(2), rect.at(3));
      renderer::DrawDynamicLine(rect.at(3), rect.at(0));
   };

   auto const drawBoundingBox = [&drawRect](const renderer::Sprite& sprite) {
      drawRect(sprite.GetTransformedRectangle());
   };

   auto const drawConeArc = [](const glm::vec2& origin, float baseAngleRad, float coneAngleDeg) {
      const float halfAngle = glm::radians(coneAngleDeg * 0.5f);
      constexpr float kEdgeLength = 160.0f;
      constexpr float kCenterLength = 190.0f;
      constexpr int kArcSegments = 8;

      const glm::vec2 centerTip =
         origin + (glm::vec2(std::cos(baseAngleRad), std::sin(baseAngleRad)) * kCenterLength);
      const float leftAngle = baseAngleRad + halfAngle;
      const float rightAngle = baseAngleRad - halfAngle;
      const glm::vec2 leftTip =
         origin + (glm::vec2(std::cos(leftAngle), std::sin(leftAngle)) * kEdgeLength);
      const glm::vec2 rightTip =
         origin + (glm::vec2(std::cos(rightAngle), std::sin(rightAngle)) * kEdgeLength);

      renderer::DrawDynamicLine(origin, centerTip);
      renderer::DrawDynamicLine(origin, leftTip);
      renderer::DrawDynamicLine(origin, rightTip);

      glm::vec2 prevArc = rightTip;
      for (int i = 1; i <= kArcSegments; ++i)
      {
         const float t = static_cast< float >(i) / static_cast< float >(kArcSegments);
         const float angle = rightAngle + ((leftAngle - rightAngle) * t);
         const glm::vec2 nextArc =
            origin + (glm::vec2(std::cos(angle), std::sin(angle)) * kEdgeLength);
         renderer::DrawDynamicLine(prevArc, nextArc);
         prevArc = nextArc;
      }
   };

   auto const drawCircle = [](const glm::vec2& center, float radius, int segments) {
      if (radius <= 0.5f || segments < 4)
      {
         return;
      }
      glm::vec2 prev = center + glm::vec2{radius, 0.0f};
      for (int i = 1; i <= segments; ++i)
      {
         const float angle =
            (static_cast< float >(i) * 2.0f * std::numbers::pi_v< float >)
            / static_cast< float >(segments);
         const glm::vec2 next = center + (glm::vec2{std::cos(angle), std::sin(angle)} * radius);
         renderer::DrawDynamicLine(prev, next);
         prev = next;
      }
   };

   auto const drawRotatedBox = [&drawRect](const glm::vec2& center, const glm::vec2& halfExtents,
                                           float rotRad) {
      const float c = std::cos(rotRad);
      const float s = std::sin(rotRad);
      auto const rot = [c, s](const glm::vec2& v) {
         return glm::vec2{(c * v.x) - (s * v.y), (s * v.x) + (c * v.y)};
      };
      drawRect({
         center + rot({halfExtents.x, halfExtents.y}),
         center + rot({-halfExtents.x, halfExtents.y}),
         center + rot({-halfExtents.x, -halfExtents.y}),
         center + rot({halfExtents.x, -halfExtents.y}),
      });
   };

   auto const drawEmitterMarker = [](const glm::vec2& origin, EmitterKind kind, bool enabled,
                                     bool selected) {
      const float r = selected ? 16.0f : 12.0f;
      if (kind == EmitterKind::Sound)
      {
         // Speaker trapezoid + concentric sound wave arcs
         const glm::vec2 b0{origin.x - r, origin.y - (r * 0.45f)};
         const glm::vec2 b1{origin.x - (r * 0.3f), origin.y - (r * 0.45f)};
         const glm::vec2 b2{origin.x + (r * 0.35f), origin.y - r};
         const glm::vec2 b3{origin.x + (r * 0.35f), origin.y + r};
         const glm::vec2 b4{origin.x - (r * 0.3f), origin.y + (r * 0.45f)};
         const glm::vec2 b5{origin.x - r, origin.y + (r * 0.45f)};
         renderer::DrawDynamicLine(b0, b1);
         renderer::DrawDynamicLine(b1, b2);
         renderer::DrawDynamicLine(b2, b3);
         renderer::DrawDynamicLine(b3, b4);
         renderer::DrawDynamicLine(b4, b5);
         renderer::DrawDynamicLine(b5, b0);

         if (enabled)
         {
            for (const float waveScale : {0.85f, 1.35f})
            {
               const float wr = r * waveScale;
               constexpr int kWaveSegs = 4;
               constexpr float kStart = -0.75f;
               constexpr float kEnd = 0.75f;
               glm::vec2 prev =
                  origin + glm::vec2{std::cos(kStart) * wr, std::sin(kStart) * wr};
               for (int i = 1; i <= kWaveSegs; ++i)
               {
                  const float t = static_cast< float >(i) / static_cast< float >(kWaveSegs);
                  const float a = kStart + ((kEnd - kStart) * t);
                  const glm::vec2 next = origin + glm::vec2{std::cos(a) * wr, std::sin(a) * wr};
                  renderer::DrawDynamicLine(prev, next);
                  prev = next;
               }
            }
         }
         else
         {
            renderer::DrawDynamicLine(origin + glm::vec2{r * 0.5f, -r * 0.5f},
                                      origin + glm::vec2{r * 1.3f, r * 0.5f});
            renderer::DrawDynamicLine(origin + glm::vec2{r * 0.5f, r * 0.5f},
                                      origin + glm::vec2{r * 1.3f, -r * 0.5f});
         }
         return;
      }

      // Diamond core for Light emitters
      const glm::vec2 top{origin.x, origin.y + r};
      const glm::vec2 bottom{origin.x, origin.y - r};
      const glm::vec2 left{origin.x - r, origin.y};
      const glm::vec2 right{origin.x + r, origin.y};
      renderer::DrawDynamicLine(top, right);
      renderer::DrawDynamicLine(right, bottom);
      renderer::DrawDynamicLine(bottom, left);
      renderer::DrawDynamicLine(left, top);

      if (enabled)
      {
         // Four diagonal light rays around the marker
         const float inner = r * 0.75f;
         const float outer = r * 1.45f;
         constexpr float kInvSqrt2 = 0.70710678f;
         for (const auto& dir : std::to_array< glm::vec2 >({
                 {kInvSqrt2, kInvSqrt2},
                 {-kInvSqrt2, kInvSqrt2},
                 {-kInvSqrt2, -kInvSqrt2},
                 {kInvSqrt2, -kInvSqrt2},
              }))
         {
            renderer::DrawDynamicLine(origin + (dir * inner), origin + (dir * outer));
         }
      }
      else
      {
         // Cross inside diamond when disabled
         renderer::DrawDynamicLine(left, right);
         renderer::DrawDynamicLine(top, bottom);
      }
   };

   auto const drawSoundZoneOverlay = [&drawCircle, &drawRotatedBox](const Emitter& emitter,
                                                                    bool detailed) {
      const auto& spec = emitter.GetSpec();
      if (spec.kind != EmitterKind::Sound)
      {
         return;
      }
      const auto pos = emitter.GetPosition();
      const float rot = emitter.GetRotation();
      if (spec.region.shape == EmitterRegionShape::Circle)
      {
         drawCircle(pos, spec.region.radius, 24);
         if (detailed && spec.region.falloff > 1.0f)
         {
            drawCircle(pos, spec.region.radius + spec.region.falloff, 24);
         }
      }
      else if (spec.region.shape == EmitterRegionShape::Rectangle)
      {
         drawRotatedBox(pos, spec.region.halfExtents, rot);
         if (detailed && spec.region.falloff > 1.0f)
         {
            drawRotatedBox(pos, spec.region.halfExtents + glm::vec2(spec.region.falloff), rot);
         }
      }
      else if (detailed && spec.sound.spatial)
      {
         drawCircle(pos, spec.sound.minDistance, 20);
         drawCircle(pos, spec.sound.maxDistance, 28);
      }
   };

   auto const drawLightConeOverlay = [&drawConeArc](const renderer::Sprite& sprite) {
      const auto material = renderer::SanitizeLighting(sprite.GetLightingMaterial());
      if (material.emissionStrength <= 0.0f || !renderer::HasCone(material))
      {
         return;
      }

      const float baseAngle =
         sprite.GetRotation()
         + glm::radians(renderer::EvaluateEmitterConeDirectionDeg(material, sprite.GetLightTime()));
      drawConeArc(sprite.GetPosition(), baseAngle, material.coneAngle);
   };

   auto const drawAttachedEmitters = [&drawEmitterMarker, &drawConeArc,
                                      &drawCircle](const GameObject& obj) {
      if (!obj.HasAttachedEmitters())
      {
         return;
      }
      const auto hostPos = obj.GetPosition();
      const float hostFacing = obj.GetWorldFacingAngle();
      for (const auto& attached : obj.GetAttachedEmitters())
      {
         const auto& spec = attached.GetSpec();
         const auto world = attached.ComputeWorldTransform(hostPos, hostFacing);
         if (glm::length(world.position - hostPos) > 1.0f)
         {
            renderer::DrawDynamicLine(hostPos, world.position);
         }
         drawEmitterMarker(world.position, spec.kind, spec.enabled, true);
         if (spec.enabled && spec.kind == EmitterKind::Light && spec.light.strength > 0.0f
             && spec.light.HasCone())
         {
            const auto mat = spec.light.ToLightingMaterial(true);
            const float coneAngleRad =
               world.rotationRad
               + glm::radians(
                  renderer::EvaluateEmitterConeDirectionDeg(mat, attached.GetLightTime()));
            drawConeArc(world.position, coneAngleRad, spec.light.coneAngle);
         }
         else if (spec.enabled && spec.kind == EmitterKind::Sound && spec.sound.spatial)
         {
            drawCircle(world.position, spec.sound.minDistance, 16);
         }
      }
   };

   // Render markers for all standalone emitters when enabled
   if (showEmitters_ && currentLevel_)
   {
      for (const auto& emitter : currentLevel_->GetEmitters())
      {
         const bool isSelected =
            (currentSelectedGameObject_ == emitter.GetID())
            || (stl::find(selectedObjects_, emitter.GetID()) != selectedObjects_.end());
         drawEmitterMarker(emitter.GetPosition(), emitter.GetKind(), emitter.IsEnabled(),
                           isSelected);
         if (!isSelected && emitter.GetKind() == EmitterKind::Sound
             && emitter.GetRegion().IsRegional())
         {
            drawSoundZoneOverlay(emitter, false);
         }
      }
   }

   auto const drawSelectedEntity = [&](Object::ID id, bool includeCone) {
      if (Object::GetTypeFromID(id) == ObjectType::EMITTER)
      {
         const auto& emitter = currentLevel_->GetEmitterRef(id);
         drawEmitterMarker(emitter.GetPosition(), emitter.GetKind(), emitter.IsEnabled(), true);
         drawRect(emitter.GetTransformedRectangle());
         if (includeCone && emitter.IsEnabled() && emitter.GetKind() == EmitterKind::Light
             && emitter.GetLightParams().strength > 0.0f && emitter.GetLightParams().HasCone())
         {
            const auto mat = emitter.GetLightParams().ToLightingMaterial(true);
            const float baseAngle =
               emitter.GetRotation()
               + glm::radians(
                  renderer::EvaluateEmitterConeDirectionDeg(mat, emitter.GetLightTime()));
            drawConeArc(emitter.GetPosition(), baseAngle, emitter.GetLightParams().coneAngle);
         }
         else if (includeCone && emitter.GetKind() == EmitterKind::Sound)
         {
            drawSoundZoneOverlay(emitter, true);
         }
      }
      else
      {
         const auto& gameObj = currentLevel_->GetGameObjectRef(id);
         const auto& sprite = gameObj.GetSprite();
         drawBoundingBox(sprite);
         if (includeCone)
         {
            drawLightConeOverlay(sprite);
            drawAttachedEmitters(gameObj);
         }
      }
   };

   for (const auto object : selectedObjects_)
   {
      drawSelectedEntity(object, true);
   }

   if (currentSelectedGameObject_ != Object::INVALID_ID)
   {
      const bool alreadyDrawn =
         stl::find(selectedObjects_, currentSelectedGameObject_) != selectedObjects_.end();
      drawSelectedEntity(currentSelectedGameObject_, !alreadyDrawn);
   }

   if (currentSelectedEditorObject_ != Object::INVALID_ID)
   {
      drawBoundingBox(GetEditorObjectRef(currentSelectedEditorObject_).GetSprite());
   }
}

void
Editor::DrawGrid() const
{
   const auto levelSize = currentLevel_->GetSize();
   const auto grad = gridCellSize_;

   const auto w = levelSize.x / grad;
   const auto h = levelSize.y / grad;
   // const auto offset = glm::ivec2(0, grad);

   for (int i = 0; i <= h; ++i)
   {
      renderer::DrawLine(glm::vec2(0, i * grad), glm::vec2(levelSize.x, i * grad));
   }

   for (int i = 0; i <= w; ++i)
   {
      renderer::DrawLine(glm::vec2(i * grad, 0), glm::vec2(i * grad, levelSize.y));
   }

   renderer::EditorData::numGridLines = renderer::EditorData::numLines;
}

void
Editor::SetGridData(bool render, int32_t cellSize)
{
   drawGrid_ = render;
   gridCellSize_ = cellSize;
}

std::pair< bool, int32_t >
Editor::GetGridData() const
{
   return {drawGrid_, gridCellSize_};
}

time::TimeStep
Editor::GetFrameTime() const
{
   return timeLastFrame_;
}

time::TimeStep
Editor::GetUpdateUITime() const
{
   return uiTime_;
}

time::TimeStep
Editor::GetRenderTime() const
{
   return renderTime_;
}

std::pair< uint32_t, uint32_t >
Editor::GetRenderOffsets() const
{
   return {numObjects_, numPathfinderNodes_};
}

void
Editor::FreeLevelData()
{
   if (levelLoaded_)
   {
      lastClickHits_.clear();
      clickedOnGizmo_ = false;
      UnselectAll();
      selectedObjects_.clear();
      copiedGameObjects_.clear();
      currentSelectedEditorObject_ = Object::INVALID_ID;
      currentSelectedGameObject_ = Object::INVALID_ID;
      editorObjectSelected_ = false;
      movementOnEditorObject_ = false;
      movementOnGameObject_ = false;
      selectingObjects_ = false;
      gizmoActive_ = false;
      renderPathfinderNodes_ = false;
      previewFogOfWar_ = false;
      auto& editorRenderData = renderer::GetRenderData();
      editorRenderData.fogOfWar.active = false;
      editorRenderData.fogOfWarPass.ResetExplored();

      pathAnimationController_.Clear();
      gui_.LevelUnloaded();
      if (currentLevel_)
      {
         currentLevel_->StopAudio();
      }
      currentLevel_.reset();
      pathfinderNodes_.clear();
      animationPoints_.clear();
      levelLoaded_ = false;

      renderer::FreeData(renderer::ApplicationType::EDITOR, false);
   }
}

void
Editor::CreateLevel(const std::string& name, const glm::ivec2& size)
{
   FreeLevelData();

   currentLevel_ = std::make_shared< Level >();
   currentLevel_->Create(this, name, size);

   camera_.Create(glm::vec3(0.0f, 0.0f, 0.0f), window_.GetSize(), renderer::Camera::originalLookAt,
                  renderer::Camera::originalUpVec, 5.0f, GetConfig().editorDisplay.viewHeight);
   camera_.SetLevelSize(currentLevel_->GetSize());

   levelLoaded_ = true;
   levelFileName_ = (LEVELS_DIR / (name + ".dgl")).string();
   gui_.LevelLoaded(currentLevel_);

   currentLevel_->GenerateTextureForCollision();

   SetupRendererData();
}

void
Editor::LoadLevel(const std::string& levelPath)
{
   FreeLevelData();

   renderer::SetAppMarker(renderer::ApplicationType::EDITOR);

   {
      SCOPED_TIMER("Total level load");

      levelFileName_ = levelPath;

      currentLevel_ = std::make_shared< Level >();
      currentLevel_->Load(this, levelPath);

      {
         SCOPED_TIMER("Animation points setup");

         const auto& enemies = currentLevel_->GetEnemies();
         const auto& objects = currentLevel_->GetObjects();
         size_t totalAnimationPoints = 0;
         std::ranges::for_each(enemies, [&totalAnimationPoints](const auto& enemy) {
            totalAnimationPoints += enemy.GetAnimationKeypoints().size();
         });
         std::ranges::for_each(objects, [&totalAnimationPoints](const auto& obj) {
            totalAnimationPoints += obj.GetAnimationKeypoints().size();
         });
         animationPoints_.reserve(std::max< size_t >(totalAnimationPoints, 1000U));

         auto const registerPoints = [this](const GameObject& gameObject) {
            for (const auto& point : gameObject.GetAnimationKeypoints())
            {
               auto& editorObject = animationPoints_.emplace_back(
                  this, point.m_end, glm::vec2(20, 20), "NodeSprite.png", point.GetID());

               if (point.m_rotationMode != AnimationPoint::RotationMode::None)
               {
                  editorObject.GetSprite().Rotate(point.m_rotation,
                                                  renderer::RotationType::degrees);
               }
               editorObject.SetName(fmt::format("AnimationPoint{}", gameObject.GetName()));
               editorObject.SetVisible(false);
               editorObject.Render();
            }
         };

         for (const auto& enemy : enemies)
         {
            registerPoints(enemy);
         }
         for (const auto& obj : objects)
         {
            registerPoints(obj);
         }
      }

      camera_.Create(glm::vec3(currentLevel_->GetPlayer().GetPosition(), 0.0f), window_.GetSize(),
                     renderer::Camera::originalLookAt, renderer::Camera::originalUpVec, 5.0f,
                     GetConfig().editorDisplay.viewHeight);
      camera_.SetLevelSize(currentLevel_->GetSize());

      levelLoaded_ = true;

      // for (const auto obj : currentLevel_->GetObjects())
      //{
      //    gui_.ObjectAdded(obj.GetID());
      // }
      // for (const auto enemy : currentLevel_->GetEnemies())
      //{
      //    gui_.ObjectAdded(enemy.GetID());
      // }
      // gui_.ObjectAdded(currentLevel_->GetPlayer().GetID());

      gui_.LevelLoaded(currentLevel_);

      currentLevel_->GenerateTextureForCollision();

      window_.MakeFocus();

      gizmo_.Initialize();
   }

   SetupRendererData();
}

void
Editor::SaveLevel(const std::string& levelPath)
{
   ResetAllObjectAnimations();
   if (!currentLevel_)
   {
      return;
   }
   currentLevel_->ResetDynamicLights();
   levelFileName_ = levelPath;
   currentLevel_->Save(levelFileName_);
   gui_.SaveConfigFile();
}

void
Editor::AddGameObject(ObjectType objectType, const glm::vec2& position)
{
   const auto ID = currentLevel_->AddGameObject(objectType, position);
   HandleGameObjectClicked(ID, false, false);

   shouldUpdateRenderer_ = true;
   gui_.ObjectAdded(ID);
   if (objectType != ObjectType::PLAYER)
   {
      gui_.RecordCreatedObjects({&ID, 1},
                                objectType == ObjectType::EMITTER ? "Add Emitter" : "Add Object");
   }
}

void
Editor::AddStandaloneEmitter(const EmitterSpec& spec, const glm::vec2& position)
{
   const auto id = currentLevel_->AddEmitter(position, spec);
   HandleGameObjectClicked(id, false, false);

   shouldUpdateRenderer_ = true;
   gui_.ObjectAdded(id);
   gui_.RecordCreatedObjects({&id, 1},
                             spec.kind == EmitterKind::Sound ? "Add Sound Emitter"
                                                             : "Add Light Emitter");
}

void
Editor::CopyGameObjects(const std::vector< Object::ID >& objectsToCopy)
{
   std::vector< Object::ID > newObjects = {};

   const auto mousePos = ScreenToGlobal(InputManager::GetMousePos());
   std::optional< glm::vec2 > offset;
   for (const auto objectToCopy : objectsToCopy)
   {
      if (!currentLevel_->HasObject(objectToCopy)
          || Object::GetTypeFromID(objectToCopy) == ObjectType::PLAYER)
      {
         continue;
      }

      if (Object::GetTypeFromID(objectToCopy) == ObjectType::EMITTER)
      {
         const auto& srcEmitter = currentLevel_->GetEmitterRef(objectToCopy);
         const auto pastedPosition = PastePosition(srcEmitter.GetPosition(), mousePos, offset);
         const auto newEmitterID =
            currentLevel_->AddEmitter(pastedPosition, srcEmitter.GetSpec());
         auto& newEmitter = currentLevel_->GetEmitterRef(newEmitterID);
         newEmitter.Rotate(srcEmitter.GetRotation());
         newEmitter.editorGroup_ = srcEmitter.editorGroup_;

         gui_.ObjectAdded(newEmitterID);
         newObjects.push_back(newEmitterID);
         shouldUpdateRenderer_ = true;
         continue;
      }

      const auto& object = currentLevel_->GetGameObjectRef(objectToCopy);
      const auto position = object.GetPosition();
      const auto size = object.GetSprite().GetSize();
      const auto hasCollision = object.GetHasCollision();
      const auto blocksFov = object.GetBlocksFov();
      const auto textureName = object.GetBaseTextureName();
      const auto atlasFrame = object.GetAtlasFrame();
      const auto rotation = object.GetSprite().GetRotation();
      const auto lighting = object.GetSprite().GetLightingMaterial();
      const auto spriteAnimation = object.GetSpriteAnimationConfig();
      const auto attachedEmitters = object.GetEmitterSpecs();

      const auto pastedPosition = PastePosition(position, mousePos, offset);
      const auto newObjectID =
         currentLevel_->AddGameObject(Object::GetTypeFromID(objectToCopy), pastedPosition);

      auto& newObject = currentLevel_->GetGameObjectRef(newObjectID);
      newObject.SetSize(size);
      newObject.SetHasCollision(hasCollision);
      newObject.SetBlocksFov(blocksFov);
      newObject.SetBaseTexture(textureName);
      if (atlasFrame.IsAtlas())
      {
         newObject.SetAtlasFrame(atlasFrame);
      }
      newObject.GetSprite().SetLightingMaterial(lighting);
      if (!attachedEmitters.empty())
      {
         newObject.SetEmitterSpecs(attachedEmitters);
      }
      if (spriteAnimation.enabled || !spriteAnimation.sheetPath.empty())
      {
         newObject.SetSpriteAnimation(spriteAnimation);
      }
      if (Object::GetTypeFromID(objectToCopy) == ObjectType::ENEMY)
      {
         dynamic_cast< Enemy& >(newObject)
            .EquipWeapon(dynamic_cast< const Enemy& >(object).GetWeaponType());
      }
      newObject.Rotate(rotation);

      gui_.ObjectAdded(newObjectID);
      newObjects.push_back(newObjectID);

      shouldUpdateRenderer_ = true;
   }

   if (!newObjects.empty())
   {
      gui_.RecordCreatedObjects(newObjects,
                                newObjects.size() == 1U ? "Paste Object" : "Paste Objects");
   }
}

void
Editor::AddObject(ObjectType objectType)
{
   utils::Assert(objectType == ObjectType::ANIMATION_POINT,
                 "Editor::AddObject only supports Animation Points!\n");

   if (currentSelectedGameObject_ == Object::INVALID_ID)
   {
      Logger::Warn("Added new Animation point without currently selected object!");
      return;
   }

   ResetObjectAnimation(currentSelectedGameObject_);
   const auto beforeSnapshot = gui_.CaptureObjectSnapshot(currentSelectedGameObject_);

   auto& baseObject = currentLevel_->GetObjectRef(currentSelectedGameObject_);
   auto& animatable = dynamic_cast< Animatable& >(baseObject);
   const auto& gameObject = dynamic_cast< const GameObject& >(baseObject);
   auto const newNode = animatable.CreateAnimationNode(
      currentSelectedGameObject_,
      gameObject.GetPosition() + static_cast< glm::vec2 >(gameObject.GetSize()));

   auto& newObject = animationPoints_.emplace_back(this, newNode.m_end, glm::ivec2(20, 20),
                                                   "NodeSprite.png", newNode.GetID());
   animatable.ResetAnimation();

   gui_.RecordObjectEdit({beforeSnapshot}, {&currentSelectedGameObject_, 1}, "Add Animation Point");

   shouldUpdateRenderer_ = true;

   HandleEditorObjectSelected(newObject);
}

void
Editor::RestoreDefaultSpriteClip(GameObject& gameObject)
{
   if (gameObject.HasSpriteAnimation())
   {
      gameObject.GetSpriteAnimator().SetClip(gameObject.GetSpriteAnimationConfig().clip);
      gameObject.ApplySpriteAnimationFrame();
   }
}

void
Editor::ToggleAnimateObject()
{
   ToggleAnimateObject(currentSelectedGameObject_);
}

void
Editor::ToggleAnimateObject(Object::ID objectID)
{
   if (!levelLoaded_ || !currentLevel_ || objectID == Object::INVALID_ID)
   {
      return;
   }

   auto& baseObject = currentLevel_->GetObjectRef(objectID);
   auto* animatable = dynamic_cast< Animatable* >(&baseObject);
   auto* gameObject = dynamic_cast< GameObject* >(&baseObject);
   if (animatable == nullptr || gameObject == nullptr || !animatable->HasAnimation())
   {
      return;
   }

   if (!pathAnimationController_.IsTracked(objectID))
   {
      animatable->SetAnimationStartRotation(gameObject->GetSprite().GetRotation()
                                            + gameObject->GetForwardAngleOffset());
   }

   const bool isNowActive =
      pathAnimationController_.ToggleObject(objectID, gameObject->GetSprite().GetRotation());
   if (!isNowActive)
   {
      RestoreDefaultSpriteClip(*gameObject);
   }
}

void
Editor::ResetObjectAnimation(Object::ID objectID)
{
   if (!levelLoaded_ || !currentLevel_ || objectID == Object::INVALID_ID)
   {
      return;
   }

   auto& baseObject = currentLevel_->GetObjectRef(objectID);
   auto* animatable = dynamic_cast< Animatable* >(&baseObject);
   auto* gameObject = dynamic_cast< GameObject* >(&baseObject);
   if (animatable == nullptr || gameObject == nullptr)
   {
      return;
   }

   animatable->ResetAnimation();
   const auto snapDelta = animatable->GetAnimationStartLocation() - gameObject->GetPosition();
   if (glm::length(snapDelta) > 0.0f)
   {
      gameObject->Move(snapDelta);
   }

   if (const auto initialRotation = pathAnimationController_.TakeResetRotation(objectID);
       initialRotation.has_value())
   {
      gameObject->Rotate(*initialRotation);
   }
   RestoreDefaultSpriteClip(*gameObject);

   if (gizmoActive_ && currentSelectedEditorObject_ == Object::INVALID_ID
       && (currentSelectedGameObject_ == objectID
           || stl::find(selectedObjects_, objectID) != selectedObjects_.end()))
   {
      RecalculateGizmoPos();
   }
}

void
Editor::ResetAllObjectAnimations()
{
   const auto trackedObjects = pathAnimationController_.TakeAllForReset();
   if (!levelLoaded_ || !currentLevel_)
   {
      return;
   }

   bool selectedObjectMoved = false;
   for (const auto& [objectID, initialRotation] : trackedObjects)
   {
      auto& baseObject = currentLevel_->GetObjectRef(objectID);
      auto* animatable = dynamic_cast< Animatable* >(&baseObject);
      auto* gameObject = dynamic_cast< GameObject* >(&baseObject);
      if (animatable == nullptr || gameObject == nullptr)
      {
         continue;
      }

      animatable->ResetAnimation();
      const auto snapDelta = animatable->GetAnimationStartLocation() - gameObject->GetPosition();
      if (glm::length(snapDelta) > 0.0f)
      {
         gameObject->Move(snapDelta);
      }
      gameObject->Rotate(initialRotation);
      RestoreDefaultSpriteClip(*gameObject);

      if (currentSelectedGameObject_ == objectID
          || stl::find(selectedObjects_, objectID) != selectedObjects_.end())
      {
         selectedObjectMoved = true;
      }
   }

   if (selectedObjectMoved && gizmoActive_ && currentSelectedEditorObject_ == Object::INVALID_ID)
   {
      RecalculateGizmoPos();
   }
}

void
Editor::SetObjectAnimationTime(Object::ID objectID, time::milliseconds time)
{
   if (!levelLoaded_ || !currentLevel_ || objectID == Object::INVALID_ID)
   {
      return;
   }

   auto& baseObject = currentLevel_->GetObjectRef(objectID);
   auto* animatable = dynamic_cast< Animatable* >(&baseObject);
   auto* gameObject = dynamic_cast< GameObject* >(&baseObject);
   if (animatable == nullptr || gameObject == nullptr || !animatable->HasAnimation())
   {
      return;
   }

   if (!pathAnimationController_.IsTracked(objectID))
   {
      animatable->SetAnimationStartRotation(gameObject->GetSprite().GetRotation()
                                            + gameObject->GetForwardAngleOffset());
   }

   pathAnimationController_.TrackForScrub(objectID, gameObject->GetSprite().GetRotation());

   const auto offset = animatable->SetAnimation(time);
   const auto targetPos = animatable->GetAnimationStartLocation() + offset;
   const auto moveDelta = targetPos - gameObject->GetPosition();
   if (glm::length(moveDelta) > 0.0f)
   {
      gameObject->Move(moveDelta);
   }

   if (const auto animRot = animatable->GetAnimationRotation(); animRot.has_value())
   {
      const float viewAngle = std::remainder(*animRot - gameObject->GetForwardAngleOffset(),
                                             2.0f * std::numbers::pi_v< float >);
      gameObject->Rotate(viewAngle);
   }

   if (gameObject->HasSpriteAnimation())
   {
      if (animatable->GetAnimationPhase() == Animatable::AnimationPhase::MOVING
          && time.count() > 0.0f)
      {
         if (!gameObject->GetSpriteAnimator().SetClip("Walk"))
         {
            gameObject->GetSpriteAnimator().SetClip("Cruise");
         }
      }
      else if (!gameObject->GetSpriteAnimator().SetClip("Idle")
               && !gameObject->GetSpriteAnimator().SetClip("Hover"))
      {
         gameObject->GetSpriteAnimator().SetClip(gameObject->GetSpriteAnimationConfig().clip);
      }
      gameObject->ApplySpriteAnimationFrame();
   }

   if (gizmoActive_ && currentSelectedEditorObject_ == Object::INVALID_ID
       && (currentSelectedGameObject_ == objectID
           || stl::find(selectedObjects_, objectID) != selectedObjects_.end()))
   {
      RecalculateGizmoPos();
   }
}

void
Editor::OnObjectRotated(Object::ID objectID)
{
   if (!levelLoaded_ || !currentLevel_ || objectID == Object::INVALID_ID
       || Object::GetTypeFromID(objectID) == ObjectType::EMITTER)
   {
      return;
   }

   auto& gameObject = currentLevel_->GetGameObjectRef(objectID);
   if (auto* animatable = dynamic_cast< Animatable* >(&currentLevel_->GetObjectRef(objectID));
       animatable != nullptr)
   {
      animatable->SetAnimationStartRotation(gameObject.GetSprite().GetRotation()
                                            + gameObject.GetForwardAngleOffset());
   }
   const bool wasActive = pathAnimationController_.IsActive(objectID);
   pathAnimationController_.UpdateInitialRotation(objectID, gameObject.GetSprite().GetRotation());
   if (wasActive)
   {
      RestoreDefaultSpriteClip(gameObject);
   }
}

bool
Editor::IsObjectAnimated() const
{
   return IsObjectAnimated(currentSelectedGameObject_);
}

bool
Editor::IsObjectAnimated(Object::ID objectID) const
{
   return objectID != Object::INVALID_ID && pathAnimationController_.IsActive(objectID);
}

void
Editor::PlayLevel()
{
   ResetAllObjectAnimations();
   if (!currentLevel_)
   {
      return;
   }
   currentLevel_->StopAudio();
   currentLevel_->ResetDynamicLights();
   // TODO: For future we'd want to check if anything got changed,
   //       so we don't always save (this can get costly later!)
   currentLevel_->Save(levelFileName_);
   playGame_ = true;
}

void
Editor::LaunchGameLoop()
{
   {
      Game game;
      game.Init(false);
      game.LoadLevel(levelFileName_);

      // TODO: Create game-thread and run it inside
      game.MainLoop();
   }

   renderer::FreeData(renderer::ApplicationType::GAME, true);
   playGame_ = false;

   renderer::SetAppMarker(renderer::ApplicationType::EDITOR);
}

void
Editor::RenderNodes(bool render)
{
   renderPathfinderNodes_ = render;
   currentLevel_->RenderPathfinder(render);
}

bool
Editor::GetRenderNodes() const
{
   return renderPathfinderNodes_;
}

void
Editor::SetPreviewSpriteAnimations(bool preview)
{
   previewSpriteAnimations_ = preview;
}

bool
Editor::GetPreviewSpriteAnimations() const
{
   return previewSpriteAnimations_;
}

void
Editor::SetPreviewPathAnimations(bool preview)
{
   if (!preview)
   {
      ResetAllObjectAnimations();
      return;
   }

   pathAnimationController_.SetGlobalPreview(true);
   if (!levelLoaded_ || !currentLevel_)
   {
      return;
   }

   auto const startObjectPreview = [this](GameObject& obj) {
      if (obj.HasAnimation())
      {
         if (!pathAnimationController_.IsTracked(obj.GetID()))
         {
            obj.SetAnimationStartRotation(obj.GetSprite().GetRotation()
                                          + obj.GetForwardAngleOffset());
         }
         pathAnimationController_.StartObject(obj.GetID(), obj.GetSprite().GetRotation());
      }
   };

   for (auto& enemy : currentLevel_->GetEnemies())
   {
      startObjectPreview(enemy);
   }
   for (auto& obj : currentLevel_->GetObjects())
   {
      startObjectPreview(obj);
   }
}

bool
Editor::GetPreviewPathAnimations() const
{
   return pathAnimationController_.IsGlobalPreviewEnabled();
}

void
Editor::SetShowEmitters(bool show)
{
   showEmitters_ = show;
}

bool
Editor::GetShowEmitters() const
{
   return showEmitters_;
}

void
Editor::SetPreviewAudio(bool preview)
{
   previewAudio_ = preview;
   if (!preview && currentLevel_)
   {
      currentLevel_->StopAudio();
   }
}

bool
Editor::GetPreviewAudio() const
{
   return previewAudio_;
}

void
Editor::SetPreviewFogOfWar(bool preview)
{
   previewFogOfWar_ = preview;
   if (preview)
   {
      renderer::GetRenderData().fogOfWarPass.ResetExplored();
   }
   if (currentLevel_)
   {
      currentLevel_->UpdateFogOfWarVisibility(0.0f, preview);
   }
}

bool
Editor::GetPreviewFogOfWar() const
{
   return previewFogOfWar_;
}

void
Editor::SetRenderAnimationPoints(bool render)
{
   auto& animatable =
      dynamic_cast< Animatable& >(currentLevel_->GetObjectRef(currentSelectedGameObject_));

   animatable.RenderAnimationSteps(render);
   SetVisibleAnimationPoints(animatable, render);
}

void
Editor::SetLockAnimationPoints(bool lock)
{
   dynamic_cast< Animatable& >(currentLevel_->GetObjectRef(currentSelectedGameObject_))
      .LockAnimationSteps(lock);
}

void
Editor::Update()
{
   const auto clampedDelta =
      time::milliseconds(std::clamp(deltaTime_.count(), 0.0f, 100.0f));

   if (levelLoaded_ && previewSpriteAnimations_ && currentLevel_)
   {
      currentLevel_->UpdateSpriteAnimations(clampedDelta);
   }

   if (levelLoaded_ && currentLevel_)
   {
      currentLevel_->UpdateDynamicLights(clampedDelta);
      currentLevel_->UpdateAudio(camera_.GetPosition(), clampedDelta.count() * 0.001f,
                                 previewAudio_, false);
      currentLevel_->UpdateFogOfWarVisibility(clampedDelta.count() * 0.001f, previewFogOfWar_);
   }

   if (levelLoaded_ && currentLevel_ && pathAnimationController_.HasActiveAnimations())
   {
      bool selectedObjectMoved = false;

      auto const stepAnimatedObject = [this, clampedDelta, &selectedObjectMoved](GameObject& obj) {
         const auto objID = obj.GetID();
         if (!pathAnimationController_.IsActive(objID))
         {
            return;
         }

         if (!obj.HasAnimation())
         {
            pathAnimationController_.Remove(objID);
            RestoreDefaultSpriteClip(obj);
            return;
         }

         const auto moveBy = obj.Animate(clampedDelta);
         const bool moved = glm::length(moveBy) > 0.0f;

         if (moved)
         {
            obj.Move(moveBy);

            if (currentSelectedGameObject_ == objID
                || stl::find(selectedObjects_, objID) != selectedObjects_.end())
            {
               selectedObjectMoved = true;
            }
         }

         if (const auto animRot = obj.GetAnimationRotation(); animRot.has_value())
         {
            const float viewAngle = std::remainder(*animRot - obj.GetForwardAngleOffset(),
                                                   2.0f * std::numbers::pi_v< float >);
            obj.Rotate(viewAngle);
         }

         if (obj.HasSpriteAnimation())
         {
            if (moved)
            {
               if (!obj.GetSpriteAnimator().SetClip("Walk"))
               {
                  obj.GetSpriteAnimator().SetClip("Cruise");
               }
            }
            else if (!obj.GetSpriteAnimator().SetClip("Idle")
                     && !obj.GetSpriteAnimator().SetClip("Hover"))
            {
               obj.GetSpriteAnimator().SetClip(obj.GetSpriteAnimationConfig().clip);
            }
            obj.ApplySpriteAnimationFrame();
         }

         if (obj.AnimationFinished())
         {
            const auto snapDelta = obj.GetAnimationStartLocation() - obj.GetPosition();
            if (glm::length(snapDelta) > 0.0f)
            {
               obj.Move(snapDelta);
               if (currentSelectedGameObject_ == objID
                   || stl::find(selectedObjects_, objID) != selectedObjects_.end())
               {
                  selectedObjectMoved = true;
               }
            }
         }
      };

      for (auto& enemy : currentLevel_->GetEnemies())
      {
         stepAnimatedObject(enemy);
      }
      for (auto& obj : currentLevel_->GetObjects())
      {
         stepAnimatedObject(obj);
      }

      if (selectedObjectMoved && gizmoActive_ && currentSelectedEditorObject_ == Object::INVALID_ID)
      {
         RecalculateGizmoPos();
      }
   }

   DrawBoundingBoxes();

   if (mouseDrag_ and selectRect_ != std::array< glm::vec2, 4 >{})
   {
      renderer::DrawDynamicLine(selectRect_.at(0), selectRect_.at(1));
      renderer::DrawDynamicLine(selectRect_.at(1), selectRect_.at(2));
      renderer::DrawDynamicLine(selectRect_.at(2), selectRect_.at(3));
      renderer::DrawDynamicLine(selectRect_.at(3), selectRect_.at(0));
   }

   {
      LOOPER_PROFILE_SCOPE_CAT("Editor UI Build", ProfileCategory::UI);
      const time::ScopedTimer uiTImer(&uiTime_);
      gui_.UpdateUI();
   }

   auto& renderData = renderer::GetRenderData();
   renderData.viewMat = camera_.viewMatrix_;
   renderData.projMat = camera_.projectionMatrix_;
   renderData.projNoZoomMat = camera_.projectionWithoutZoom_;
   if (levelLoaded_ && currentLevel_)
   {
      const auto& player = currentLevel_->GetPlayer();
      const auto& fogSettings = currentLevel_->GetFogOfWarSettings();
      const auto levelSize = currentLevel_->GetSize();
      renderData.fogOfWar = {
         .viewerPos = player.GetCenteredPosition(),
         .worldBounds = {0.0f, 0.0f, static_cast< float >(std::max(levelSize.x, 1)),
                         static_cast< float >(std::max(levelSize.y, 1))},
         .playerRenderIdx = player.GetSprite().GetRenderIdx(),
         .settings = fogSettings,
         .active = previewFogOfWar_ && fogSettings.enabled,
      };
   }
   else
   {
      renderData.fogOfWar.active = false;
   }
}

void
Editor::UpdateAnimationData(Object::ID object, bool updateStartLocation)
{
   if (Object::GetTypeFromID(object) == ObjectType::EMITTER)
   {
      return;
   }
   auto& baseObject = currentLevel_->GetObjectRef(object);
   auto& gameObject = dynamic_cast< GameObject& >(baseObject);

   auto* animatable = dynamic_cast< Animatable* >(&baseObject);
   if (animatable)
   {
      if (updateStartLocation)
      {
         if (pathAnimationController_.IsActive(object))
         {
            RestoreDefaultSpriteClip(gameObject);
         }
         pathAnimationController_.Remove(object);
         animatable->SetAnimationStartLocation(gameObject.GetPosition());
         animatable->ResetAnimation();
      }
      animatable->UpdateAnimationData();
   }
}

glm::vec2
Editor::GetWindowSize() const
{
   return window_.GetSize();
}

const glm::mat4&
Editor::GetProjection() const
{
   return camera_.GetProjectionMatrix();
}

const glm::mat4&
Editor::GetViewMatrix() const
{
   return camera_.GetViewMatrix();
}

float
Editor::GetZoomLevel() const
{
   return camera_.GetZoomLevel();
}

bool
Editor::IsRunning() const
{
   return isRunning_;
}

void
Editor::Shutdown()
{
   isRunning_ = false;
}

void
Editor::MainLoop()
{
   const float targetTimeMicro = GetConfig().simulation.TargetTimeMicro();
   auto frameAccumulator = time::microseconds(targetTimeMicro);
   time::Stopwatch watch;
   timer_.ToggleTimer();

   while (IsRunning())
   {
      timer_.ToggleTimer();
      frameAccumulator += timer_.GetMicroDeltaTime();

      if (frameAccumulator.count() < targetTimeMicro)
      {
         const double remainingSeconds =
            static_cast< double >(targetTimeMicro - frameAccumulator.count()) * 1e-6;
         if (remainingSeconds > 0.001)
         {
            glfwWaitEventsTimeout(remainingSeconds);
         }
         else
         {
            std::this_thread::yield();
         }
         continue;
      }

      const float elapsedMicro = frameAccumulator.count();
      frameAccumulator = time::microseconds(0);

      Profiler::BeginFrame();
      watch.Start();
      const time::ScopedTimer frameTimer(&timeLastFrame_);

      deltaTime_ = time::milliseconds(std::clamp(elapsedMicro * 1e-3f, 0.1f, 100.0f));
      {
         LOOPER_PROFILE_SCOPE_CAT("Input Poll", ProfileCategory::General);
         InputManager::PollEvents();
      }

      if (windowInFocus_)
      {
         {
            LOOPER_PROFILE_SCOPE_CAT("Work Queue", ProfileCategory::General);
            // Run all deffered work units
            workQueue_.RunWorkUnits();
         }

         {
            LOOPER_PROFILE_SCOPE_CAT("Editor Update", ProfileCategory::Simulation);
            if (window_.SyncSize())
            {
               camera_.Resize(window_.GetSize());
            }
            Update();
         }

         const time::ScopedTimer renderTimer(&renderTime_);
         renderer::Render(this);
      }

      timeLastFrame_ = watch.Stop();

      frameTimer_ += elapsedMicro * 1e-6f;
      ++frames_;
      if (frameTimer_ >= 1.0f)
      {
         framesLastSecond_ = frames_;
         frameTimer_ = 0.0f;
         frames_ = 0;
      }

      renderer::EditorData::curDynLineIdx = 0;
      if (levelLoaded_ and currentLevel_->GetPathfinder().IsInitialized())
      {
         LOOPER_PROFILE_SCOPE_CAT("Collision Texture", ProfileCategory::Render);
         currentLevel_->UpdateCollisionTexture();
         currentLevel_->GetPathfinder().ClearPerFrameData();
      }

      Profiler::EndFrame();

      if (playGame_)
      {
         LaunchGameLoop();
         frameAccumulator = time::microseconds(targetTimeMicro);
         timer_.ToggleTimer();
      }
   }
}

} // namespace looper
