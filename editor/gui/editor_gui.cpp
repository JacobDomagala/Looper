#include "editor_gui.hpp"
#include "animatable.hpp"
#include "editor.hpp"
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

#include <GLFW/glfw3.h>
#include <fmt/format.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <set>

namespace looper {

EditorGUI::EditorGUI(Editor& parent) : parent_(parent)
{
}

void
EditorGUI::RecalculateCommonProperties()
{
   if (selectedObjects_.empty())
   {
      return;
   }

   const auto& [idFirst, collisionFirst, layerFirst, groupFirst] = selectedObjects_.front();
   commonRenderLayer_ = {true, layerFirst};
   commonCollision_ = {true, collisionFirst};
   commonGroup_ = {true, groupFirst};

   for (uint32_t idx = 1; idx < selectedObjects_.size(); idx++)
   {
      const auto& [id, collision, layer, group] = selectedObjects_.at(idx);
      if (commonRenderLayer_.first and (layer != commonRenderLayer_.second))
      {
         commonRenderLayer_.first = false;
      }

      if (commonCollision_.first and (collision != commonCollision_.second))
      {
         commonCollision_.first = false;
      }

      if (commonGroup_.first and (group != commonGroup_.second))
      {
         commonGroup_.first = false;
      }
   }
}

void
EditorGUI::UpdateGroupForSelection(const std::string& groupName)
{
   std::vector< Object::ID > affectedIDs;
   if (currentlySelectedGameObject_ != Object::INVALID_ID)
   {
      affectedIDs.push_back(currentlySelectedGameObject_);
   }
   else
   {
      affectedIDs.reserve(selectedObjects_.size());
      for (const auto& object : selectedObjects_)
      {
         affectedIDs.push_back(object.ID);
      }
   }

   std::vector< ObjectSnapshot > beforeSnapshots;
   beforeSnapshots.reserve(affectedIDs.size());
   for (const auto id : affectedIDs)
   {
      beforeSnapshots.push_back(CaptureObjectSnapshot(id));
   }

   if (currentlySelectedGameObject_ != Object::INVALID_ID)
   {
      auto& objRef = parent_.GetLevel().GetGameObjectRef(currentlySelectedGameObject_);
      if (objRef.editorGroup_ != groupName)
      {
         if (const auto groupIt = groups_.find(objRef.editorGroup_); groupIt != groups_.end())
         {
            std::erase(groupIt->second, currentlySelectedGameObject_);
         }

         groups_[groupName].push_back(currentlySelectedGameObject_);
         objRef.editorGroup_ = groupName;
         if (const auto selIt = stl::find_if(
                selectedObjects_,
                [this](const auto& obj) { return obj.ID == currentlySelectedGameObject_; });
             selIt != selectedObjects_.end())
         {
            selIt->group = groupName;
         }
      }
   }
   else
   {
      for (auto& object : selectedObjects_)
      {
         auto& objRef = parent_.GetLevel().GetGameObjectRef(object.ID);
         if (objRef.editorGroup_ == groupName)
         {
            continue;
         }

         if (const auto groupIt = groups_.find(object.group); groupIt != groups_.end())
         {
            std::erase(groupIt->second, object.ID);
         }

         groups_[groupName].push_back(object.ID);
         object.group = groupName;
         objRef.editorGroup_ = groupName;
      }
   }

   RecalculateCommonProperties();
   RecordObjectEdit(std::move(beforeSnapshots), affectedIDs, "Change Group");
}

void
EditorGUI::DeleteGroup(const std::string& groupName)
{
   const auto& objs = groups_.at(groupName);

   for (auto const obj : objs)
   {
      auto& objRef = parent_.GetLevel().GetGameObjectRef(obj);
      objRef.editorGroup_ = "Default";
      groups_.at("Default").push_back(obj);
   }

   groups_.erase(groupName);
   groupNames_.erase(stl::find(groupNames_, groupName));

   parent_.UnselectAll();
}

void
EditorGUI::CreateNewGroup()
{
   const auto halfSize = windowSize_ / 2.0f;

   static std::string name = "New Group";

   ImGui::SetNextWindowPos({halfSize.x - 160, halfSize.y - 40});
   ImGui::SetNextWindowSize({300, 140});
   ImGui::Begin("Create New Group", nullptr, ImGuiWindowFlags_NoResize);

   ImGui::Text("Name:");
   ImGui::Dummy(ImVec2(2.0f, 0.0f));
   ImGui::SameLine();
   ImGui::SetNextItemWidth(ImGui::GetWindowWidth() * 0.6f);

   ImGui::InputText("##NewGroupName", name.data(), name.capacity() + 1);

   ImGui::Dummy(ImVec2(0.0f, 5.0f));
   ImGui::Dummy(ImVec2(ImGui::GetWindowWidth() / 10.0f, 0.0f));
   ImGui::SameLine();

   if (ImGui::Button("Create", {ImGui::GetWindowWidth() / 3.0f, 35}))
   {
      newGroupPushed_ = false;
      groupNames_.push_back(name);
      groups_[name] = {};
      UpdateGroupForSelection(name);
   }

   ImGui::SameLine();
   ImGui::Dummy(ImVec2(2.0f, 0.0f));
   ImGui::SameLine();
   if (ImGui::Button("Cancel", {ImGui::GetWindowWidth() / 3.0f, 35}))
   {
      newGroupPushed_ = false;
   }

   ImGui::End();
}

void
EditorGUI::EditGroup(const std::string& oldName)
{
   const auto halfSize = windowSize_ / 2.0f;

   ImGui::SetNextWindowPos({halfSize.x - 160, halfSize.y - 40});
   ImGui::SetNextWindowSize({300, 140});
   ImGui::Begin("Edit Group", nullptr, ImGuiWindowFlags_NoResize);

   ImGui::Text("Name:");
   ImGui::Dummy(ImVec2(2.0f, 0.0f));
   ImGui::SameLine();
   ImGui::SetNextItemWidth(ImGui::GetWindowWidth() * 0.6f);

   static std::string newName = oldName;
   ImGui::InputText("##NewGroupName", newName.data(), newName.capacity() + 1);

   ImGui::Dummy(ImVec2(0.0f, 5.0f));
   ImGui::Dummy(ImVec2(ImGui::GetWindowWidth() / 10.0f, 0.0f));
   ImGui::SameLine();

   if (ImGui::Button("Rename", {ImGui::GetWindowWidth() / 3.0f, 35}))
   {
      renameGroupPushed_ = false;
      const auto& objects = groups_.at(oldName);
      for (auto const obj : objects)
      {
         parent_.GetLevel().GetGameObjectRef(obj).editorGroup_ = newName;
      }

      *stl::find(groupNames_, oldName) = newName;

      groups_[newName] = groups_.at(oldName);
      groups_.erase(oldName);
   }

   ImGui::SameLine();
   ImGui::Dummy(ImVec2(2.0f, 0.0f));
   ImGui::SameLine();
   if (ImGui::Button("Cancel", {ImGui::GetWindowWidth() / 3.0f, 35}))
   {
      renameGroupPushed_ = false;
   }

   ImGui::End();
}

void
EditorGUI::KeyCallback(KeyEvent& event)
{
   auto& io = ImGui::GetIO();
   const bool pressed = event.action_ != GLFW_RELEASE;
   const auto mods = static_cast< uint32_t >(event.mods_);
   io.AddKeyEvent(ImGuiMod_Ctrl, (mods & static_cast< uint32_t >(GLFW_MOD_CONTROL)) != 0U);
   io.AddKeyEvent(ImGuiMod_Shift, (mods & static_cast< uint32_t >(GLFW_MOD_SHIFT)) != 0U);
   io.AddKeyEvent(ImGuiMod_Alt, (mods & static_cast< uint32_t >(GLFW_MOD_ALT)) != 0U);
   io.AddKeyEvent(ImGuiMod_Super, (mods & static_cast< uint32_t >(GLFW_MOD_SUPER)) != 0U);

   const auto imguiKey = KeyToImGuiKey(event.key_);
   if (imguiKey != ImGuiKey_None)
   {
      io.AddKeyEvent(imguiKey, pressed);
   }

   const bool ctrlHeld = (mods & static_cast< uint32_t >(GLFW_MOD_CONTROL)) != 0U;
   const bool isUndoRedoShortcut =
      ctrlHeld && !io.WantTextInput && (event.key_ == GLFW_KEY_Z || event.key_ == GLFW_KEY_Y);

   if (io.WantCaptureKeyboard && !isUndoRedoShortcut)
   {
      event.handled_ = true;
   }
}

void
EditorGUI::CharCallback(CharEvent& event)
{
   auto& io = ImGui::GetIO();
   io.AddInputCharacter(event.key_);
}

void
EditorGUI::MouseButtonCallback(MouseButtonEvent& event)
{
   auto& io = ImGui::GetIO();
   const auto mods = static_cast< uint32_t >(event.mods_);
   io.AddKeyEvent(ImGuiMod_Ctrl, (mods & static_cast< uint32_t >(GLFW_MOD_CONTROL)) != 0U);
   io.AddKeyEvent(ImGuiMod_Shift, (mods & static_cast< uint32_t >(GLFW_MOD_SHIFT)) != 0U);
   io.AddKeyEvent(ImGuiMod_Alt, (mods & static_cast< uint32_t >(GLFW_MOD_ALT)) != 0U);
   io.AddKeyEvent(ImGuiMod_Super, (mods & static_cast< uint32_t >(GLFW_MOD_SUPER)) != 0U);

   if (event.button_ >= 0 && event.button_ < ImGuiMouseButton_COUNT)
   {
      io.AddMouseButtonEvent(event.button_, event.action_ == GLFW_PRESS);
   }
}

void
EditorGUI::CursorPositionCallback(CursorPositionEvent& event)
{
   auto& io = ImGui::GetIO();
   io.AddMousePosEvent(static_cast< float >(event.xPos_), static_cast< float >(event.yPos_));
}

void
EditorGUI::MouseScrollCallback(MouseScrollEvent& event)
{
   auto& io = ImGui::GetIO();
   io.AddMouseWheelEvent(static_cast< float >(event.xOffset_),
                         static_cast< float >(event.yOffset_));
}

void
EditorGUI::WindowFocusCallback(WindowFocusEvent& event)
{
   auto& io = ImGui::GetIO();
   io.AddFocusEvent(event.focus_ != 0);
}

void
EditorGUI::Init()
{
   // Setup Dear ImGui context before registering input callbacks
   IMGUI_CHECKVERSION();
   ImGui::CreateContext();

   SetStyle();

   PrepareResources();
   PreparePipeline();

   auto* window = parent_.GetWindow().GetWindowHandle();
   auto& io = ImGui::GetIO();
   io.AddFocusEvent(glfwGetWindowAttrib(window, GLFW_FOCUSED) != 0);

   double mouseX = 0.0;
   double mouseY = 0.0;
   glfwGetCursorPos(window, &mouseX, &mouseY);
   io.AddMousePosEvent(static_cast< float >(mouseX), static_cast< float >(mouseY));

   InputManager::RegisterForInput(window, this);
}

void
EditorGUI::Shutdown()
{
   if (renderer::Data::vk_device != VK_NULL_HANDLE)
   {
      vkDeviceWaitIdle(renderer::Data::vk_device);

      for (auto& buffer : renderer::EditorData::vertexBuffer_)
      {
         buffer.Destroy();
      }
      for (auto& buffer : renderer::EditorData::indexBuffer_)
      {
         buffer.Destroy();
      }
      renderer::EditorData::vertexBuffer_.clear();
      renderer::EditorData::indexBuffer_.clear();
      renderer::EditorData::vertexCount_.clear();
      renderer::EditorData::indexCount_.clear();

      if (renderer::EditorData::pipeline_ != VK_NULL_HANDLE)
      {
         vkDestroyPipeline(renderer::Data::vk_device, renderer::EditorData::pipeline_, nullptr);
         renderer::EditorData::pipeline_ = VK_NULL_HANDLE;
      }
      if (renderer::EditorData::pipelineLayout_ != VK_NULL_HANDLE)
      {
         vkDestroyPipelineLayout(renderer::Data::vk_device, renderer::EditorData::pipelineLayout_,
                                 nullptr);
         renderer::EditorData::pipelineLayout_ = VK_NULL_HANDLE;
      }
      if (renderer::EditorData::descriptorPool_ != VK_NULL_HANDLE)
      {
         vkDestroyDescriptorPool(renderer::Data::vk_device, renderer::EditorData::descriptorPool_,
                                 nullptr);
         renderer::EditorData::descriptorPool_ = VK_NULL_HANDLE;
         renderer::EditorData::descriptorSet_ = VK_NULL_HANDLE;
      }
      if (renderer::EditorData::descriptorSetLayout_ != VK_NULL_HANDLE)
      {
         vkDestroyDescriptorSetLayout(renderer::Data::vk_device,
                                      renderer::EditorData::descriptorSetLayout_, nullptr);
         renderer::EditorData::descriptorSetLayout_ = VK_NULL_HANDLE;
      }
      if (renderer::EditorData::sampler_ != VK_NULL_HANDLE)
      {
         vkDestroySampler(renderer::Data::vk_device, renderer::EditorData::sampler_, nullptr);
         renderer::EditorData::sampler_ = VK_NULL_HANDLE;
      }
      if (renderer::EditorData::m_fontView != VK_NULL_HANDLE)
      {
         vkDestroyImageView(renderer::Data::vk_device, renderer::EditorData::m_fontView, nullptr);
         renderer::EditorData::m_fontView = VK_NULL_HANDLE;
      }
      if (renderer::EditorData::fontImage_ != VK_NULL_HANDLE)
      {
         vmaDestroyImage(renderer::Data::vk_hAllocator, renderer::EditorData::fontImage_,
                         renderer::EditorData::fontAllocation_);
         renderer::EditorData::fontImage_ = VK_NULL_HANDLE;
         renderer::EditorData::fontAllocation_ = VK_NULL_HANDLE;
      }
   }

   if (ImGui::GetCurrentContext() != nullptr)
   {
      ImGui::DestroyContext();
   }
}

bool
EditorGUI::IsBlockingEvents()
{
   const ImGuiIO& io = ImGui::GetIO();
   return io.WantCaptureMouse || io.WantTextInput;
}

void
EditorGUI::UpdateUI()
{
   ImGuiIO& io = ImGui::GetIO();
   auto* window = parent_.GetWindow().GetWindowHandle();
   int32_t windowW = 0;
   int32_t windowH = 0;
   int32_t fbW = 0;
   int32_t fbH = 0;
   glfwGetWindowSize(window, &windowW, &windowH);
   glfwGetFramebufferSize(window, &fbW, &fbH);
   if (windowW > 0 && windowH > 0)
   {
      io.DisplaySize = ImVec2(static_cast< float >(windowW), static_cast< float >(windowH));
      io.DisplayFramebufferScale = ImVec2(static_cast< float >(fbW) / static_cast< float >(windowW),
                                          static_cast< float >(fbH) / static_cast< float >(windowH));
   }
   else
   {
      io.DisplaySize = ImVec2(parent_.GetWindowSize().x, parent_.GetWindowSize().y);
   }

   const float deltaSec = parent_.GetDeltaTime().count() * 1e-3f;
   io.DeltaTime = deltaSec > 0.0f ? deltaSec : (1.0f / 60.0f);

   ImGui::NewFrame();

   windowSize_ = {io.DisplaySize.x, io.DisplaySize.y};

   windowWidth_ = windowSize_.x / 7;
   toolsWindowHeight_ = std::max(windowSize_.y / 14.0f, 96.0f);
   levelWindowHeight_ = windowSize_.y - toolsWindowHeight_;
   gameObjectWindowHeight_ = windowSize_.y;

   RenderMainPanel();

   if (currentLevel_)
   {
      RenderLevelMenu();
   }

   if (!parent_.GetSelectedObjects().empty())
   {
      RenderSelectedObjectsMenu();
   }
   else if (currentlySelectedGameObject_ != Object::INVALID_ID)
   {
      RenderGameObjectMenu();
   }

   if (exitPushed_)
   {
      RenderExitWindow();
   }

   RenderProfilerWindow();

   if (!ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))
   {
      FlushPendingUIEdits();
   }

   ImGui::Render();

   setScrollTo_ = {};
}

void
EditorGUI::LevelLoaded(const std::shared_ptr< Level >& loadedLevel)
{
   CancelPendingObjectEdit();
   hasPendingLightingEdit_ = false;
   history_.Clear();

   currentLevel_ = loadedLevel;
   startAnimationPointSelected_ = false;
   const auto& objects = currentLevel_->GetObjects();

   for (const auto& object : objects)
   {
      objectsInfo_[object.GetID()] = {
         .description =
            fmt::format("[{}] {} ({:.2f}, {:.2f})", object.GetTypeString().c_str(),
                        object.GetName().c_str(), object.GetPosition().x, object.GetPosition().y),
         .selected = false,
      };

      groups_[object.editorGroup_].emplace_back(object.GetID());
   }

   const auto& enemies = currentLevel_->GetEnemies();
   for (const auto& enemy : enemies)
   {
      objectsInfo_[enemy.GetID()] = {
         .description =
            fmt::format("[{}] {} ({:.2f}, {:.2f})", enemy.GetTypeString().c_str(),
                        enemy.GetName().c_str(), enemy.GetPosition().x, enemy.GetPosition().y),
         .selected = false,
      };

      groups_[enemy.editorGroup_].emplace_back(enemy.GetID());
   }

   const auto& player = currentLevel_->GetPlayer();
   if (player.GetID() != Object::INVALID_ID)
   {
      objectsInfo_[player.GetID()] = {
         .description =
            fmt::format("[{}] {} ({:.2f}, {:.2f})", player.GetTypeString().c_str(),
                        player.GetName().c_str(), player.GetPosition().x, player.GetPosition().y),
         .selected = false,
      };

      groups_[player.editorGroup_].emplace_back(player.GetID());
   }

   LoadConfigFile();
}

void
EditorGUI::LevelUnloaded()
{
   CancelPendingObjectEdit();
   hasPendingLightingEdit_ = false;
   history_.Clear();

   currentlySelectedGameObject_ = Object::INVALID_ID;
   setScrollTo_ = Object::INVALID_ID;
   selectedObjects_.clear();
   objectsInfo_.clear();
   groups_.clear();
   groupNames_ = {"Create New", "Default"};
   selectedGroup_.clear();
   filterType_ = "All";
   filterGroup_ = "All";
   currentLevel_.reset();
}

void
EditorGUI::LoadConfigFile()
{
   auto const fileName = parent_.GetLevelFileName();

   // Load the editor configuration file
   auto json = FileManager::LoadJsonFile(
      fmt::format("{}.editor.dgl", fileName.substr(0, fileName.size() - 4)));

   groupNames_ = json.at("GROUPS");
}

void
EditorGUI::SaveConfigFile() const
{
   nlohmann::json json;

   json.emplace("GROUPS", groupNames_);

   auto const fileName = parent_.GetLevelFileName();
   FileManager::SaveJsonFile(fmt::format("{}.editor.dgl", fileName.substr(0, fileName.size() - 4)),
                             json);
}

void
EditorGUI::ObjectSelected(Object::ID ID, bool groupSelect)
{
   FlushPendingUIEdits();

   objectsInfo_[ID].selected = true;
   setScrollTo_ = ID;

   const auto& gameObject = parent_.GetLevel().GetGameObjectRef(ID);
   if (const auto selIt =
          stl::find_if(selectedObjects_, [ID](const auto& obj) { return obj.ID == ID; });
       selIt == selectedObjects_.end())
   {
      selectedObjects_.emplace_back(SelectedObjectInfo{
         .ID = ID,
         .collision = gameObject.GetHasCollision(),
         .layer = gameObject.GetSprite().GetRenderInfo().layer,
         .group = gameObject.editorGroup_,
      });
   }
   else
   {
      selIt->collision = gameObject.GetHasCollision();
      selIt->layer = gameObject.GetSprite().GetRenderInfo().layer;
      selIt->group = gameObject.editorGroup_;
   }

   RecalculateCommonProperties();

   if (not groupSelect)
   {
      if (currentlySelectedGameObject_ != ID)
      {
         startAnimationPointSelected_ = false;
      }
      currentlySelectedGameObject_ = ID;
   }
}

void
EditorGUI::ObjectUnselected(Object::ID ID)
{
   FlushPendingUIEdits();

   if (currentlySelectedGameObject_ == ID)
   {
      currentlySelectedGameObject_ = Object::INVALID_ID;
      startAnimationPointSelected_ = false;
   }

   if (const auto infoIt = objectsInfo_.find(ID); infoIt != objectsInfo_.end())
   {
      infoIt->second.selected = false;
   }

   if (const auto selIt =
          stl::find_if(selectedObjects_, [ID](const auto& obj) { return obj.ID == ID; });
       selIt != selectedObjects_.end())
   {
      selectedObjects_.erase(selIt);
      RecalculateCommonProperties();
   }

   if (selectedObjects_.empty())
   {
      selectedGroup_ = "";
   }
}

void
EditorGUI::ObjectUpdated(Object::ID ID)
{
   const auto& object = parent_.GetLevel().GetObjectRef(ID);

   switch (object.GetType())
   {
      case ObjectType::ENEMY:
      case ObjectType::PLAYER:
      case ObjectType::OBJECT: {
         const auto& gameObject = static_cast< const GameObject& >(object);

         objectsInfo_[ID].description = fmt::format(
            "[{}] {} ({:.2f}, {:.2f})", gameObject.GetTypeString().c_str(),
            gameObject.GetName().c_str(), gameObject.GetPosition().x, gameObject.GetPosition().y);
      }
      break;

      case ObjectType::EDITOR_OBJECT:
      case ObjectType::ANIMATION_POINT:
      case ObjectType::NONE:
      case ObjectType::PATHFINDER_NODE: {
         // We don't care
      }
   }
}

void
EditorGUI::ObjectDeleted(Object::ID ID)
{
   if (currentlySelectedGameObject_ == ID)
   {
      currentlySelectedGameObject_ = Object::INVALID_ID;
      startAnimationPointSelected_ = false;
   }

   objectsInfo_.erase(ID);

   if (const auto selIt =
          stl::find_if(selectedObjects_, [ID](const auto& obj) { return obj.ID == ID; });
       selIt != selectedObjects_.end())
   {
      selectedObjects_.erase(selIt);
      RecalculateCommonProperties();
   }

   for (auto& [groupName, members] : groups_)
   {
      std::erase(members, ID);
   }

   if (selectedObjects_.empty())
   {
      selectedGroup_ = "";
   }
}

void
EditorGUI::ObjectAdded(Object::ID ID)
{
   const auto& object = parent_.GetLevel().GetGameObjectRef(ID);
   const bool isSelected =
      (currentlySelectedGameObject_ == ID)
      || std::ranges::any_of(selectedObjects_, [ID](const auto& sel) { return sel.ID == ID; });

   objectsInfo_[ID] = {
      .description =
         fmt::format("[{}] {} ({:.2f}, {:.2f})", object.GetTypeString().c_str(),
                     object.GetName().c_str(), object.GetPosition().x, object.GetPosition().y),
      .selected = isSelected,
   };

   const auto& groupName =
      object.editorGroup_.empty() ? std::string("Default") : object.editorGroup_;
   if (stl::find(groupNames_, groupName) == groupNames_.end())
   {
      groupNames_.push_back(groupName);
   }
   auto& groupVec = groups_[groupName];
   if (stl::find(groupVec, ID) == groupVec.end())
   {
      groupVec.push_back(ID);
   }
}

ObjectSnapshot
EditorGUI::CaptureObjectSnapshot(Object::ID id) const
{
   ObjectSnapshot snap;
   if (!currentLevel_ || !currentLevel_->HasObject(id))
   {
      return snap;
   }

   const auto& gameObject = currentLevel_->GetGameObjectRef(id);
   snap.id = gameObject.GetID();
   snap.type = gameObject.GetType();
   snap.name = gameObject.GetName();
   snap.position = gameObject.GetPosition();
   snap.size = gameObject.GetSprite().GetSize();
   snap.rotation = gameObject.GetSprite().GetRotation();
   snap.baseTexture = gameObject.GetBaseTextureName();
   snap.atlasFrame = gameObject.GetAtlasFrame();
   snap.spriteAnimation = gameObject.GetSpriteAnimationConfig();
   snap.lighting = gameObject.GetSprite().GetLightingMaterial();
   snap.renderLayer = gameObject.GetSprite().GetRenderInfo().layer;
   snap.hasCollision = gameObject.GetHasCollision();
   snap.editorGroup = gameObject.editorGroup_;
   snap.animationType = gameObject.GetAnimationType();
   snap.startAnimationPoint = gameObject.GetStartAnimationPoint();
   snap.animationPoints = gameObject.GetAnimationKeypoints();
   return snap;
}

void
EditorGUI::ApplyObjectSnapshot(const ObjectSnapshot& snapshot)
{
   if (!currentLevel_ || !currentLevel_->HasObject(snapshot.id))
   {
      return;
   }

   Object::ID previouslySelectedPointID = Object::INVALID_ID;
   const auto selectedLinkedID = parent_.GetSelectedEditorObject();
   if (Object::GetTypeFromID(selectedLinkedID) == ObjectType::ANIMATION_POINT)
   {
      const auto& gameObj = currentLevel_->GetGameObjectRef(snapshot.id);
      const auto& kps = gameObj.GetAnimationKeypoints();
      if (std::ranges::any_of(
             kps, [selectedLinkedID](const auto& kp) { return kp.GetID() == selectedLinkedID; }))
      {
         previouslySelectedPointID = selectedLinkedID;
      }
   }

   parent_.ResetObjectAnimation(snapshot.id);
   if (onRemoveAnimationPointEditorObjects_)
   {
      onRemoveAnimationPointEditorObjects_(snapshot.id);
   }

   auto& gameObject = currentLevel_->GetGameObjectRef(snapshot.id);
   gameObject.SetName(snapshot.name);

   if (gameObject.GetSprite().GetRenderInfo().layer != snapshot.renderLayer)
   {
      gameObject.GetSprite().ChangeRenderLayer(snapshot.renderLayer);
   }

   const auto posDelta = snapshot.position - gameObject.GetPosition();
   if (glm::length(posDelta) > 1e-6f)
   {
      gameObject.Move(posDelta);
   }
   gameObject.GetSprite().SetInitialPosition(snapshot.position);

   if (!FloatEqual(gameObject.GetSprite().GetSize().x, snapshot.size.x)
       || !FloatEqual(gameObject.GetSprite().GetSize().y, snapshot.size.y))
   {
      gameObject.SetSize(snapshot.size);
   }

   if (!FloatEqual(gameObject.GetSprite().GetRotation(), snapshot.rotation))
   {
      gameObject.Rotate(snapshot.rotation);
   }

   if (!snapshot.baseTexture.empty() && gameObject.GetBaseTextureName() != snapshot.baseTexture)
   {
      gameObject.SetBaseTexture(snapshot.baseTexture);
   }

   if (!(gameObject.GetAtlasFrame() == snapshot.atlasFrame))
   {
      gameObject.SetAtlasFrame(snapshot.atlasFrame);
   }

   const auto& curAnim = gameObject.GetSpriteAnimationConfig();
   const bool animChanged = curAnim.enabled != snapshot.spriteAnimation.enabled
                            || curAnim.sheetPath != snapshot.spriteAnimation.sheetPath
                            || curAnim.character != snapshot.spriteAnimation.character
                            || curAnim.clip != snapshot.spriteAnimation.clip
                            || !FloatEqual(curAnim.speed, snapshot.spriteAnimation.speed)
                            || curAnim.playing != snapshot.spriteAnimation.playing;
   if (animChanged)
   {
      gameObject.SetSpriteAnimation(snapshot.spriteAnimation);
   }

   if (!LightingMaterialsEqual(gameObject.GetSprite().GetLightingMaterial(), snapshot.lighting))
   {
      gameObject.GetSprite().SetLightingMaterial(snapshot.lighting);
   }

   if (gameObject.GetHasCollision() != snapshot.hasCollision)
   {
      gameObject.SetHasCollision(snapshot.hasCollision);
   }

   if (gameObject.editorGroup_ != snapshot.editorGroup)
   {
      if (const auto oldGroupIt = groups_.find(gameObject.editorGroup_);
          oldGroupIt != groups_.end())
      {
         std::erase(oldGroupIt->second, snapshot.id);
      }

      const auto& newGroup =
         snapshot.editorGroup.empty() ? std::string("Default") : snapshot.editorGroup;
      if (stl::find(groupNames_, newGroup) == groupNames_.end())
      {
         groupNames_.push_back(newGroup);
      }
      auto& newGroupVec = groups_[newGroup];
      if (stl::find(newGroupVec, snapshot.id) == newGroupVec.end())
      {
         newGroupVec.push_back(snapshot.id);
      }
      gameObject.editorGroup_ = newGroup;
   }

   gameObject.SetAnimationType(snapshot.animationType);
   auto startPoint = snapshot.startAnimationPoint;
   startPoint.m_parent = snapshot.id;
   gameObject.SetStartAnimationPoint(startPoint);

   auto keypoints = snapshot.animationPoints;
   for (auto& kp : keypoints)
   {
      kp.m_parent = snapshot.id;
   }
   gameObject.SetAnimationKeypoints(std::move(keypoints));
   gameObject.SetAnimationStartLocation(snapshot.position);
   gameObject.SetAnimationStartRotation(gameObject.GetSprite().GetRotation()
                                        + gameObject.GetForwardAngleOffset());
   gameObject.ResetAnimation();
   gameObject.UpdateAnimationData();
   if (onAddAnimationPointEditorObjects_)
   {
      onAddAnimationPointEditorObjects_(snapshot.id);
   }

   gameObject.SyncCollision();
   ObjectUpdated(snapshot.id);

   if (const auto selIt = stl::find_if(
          selectedObjects_, [id = snapshot.id](const auto& sel) { return sel.ID == id; });
       selIt != selectedObjects_.end())
   {
      selIt->collision = gameObject.GetHasCollision();
      selIt->layer = gameObject.GetSprite().GetRenderInfo().layer;
      selIt->group = gameObject.editorGroup_;
   }

   if (parent_.GetSelectedGameObject() == snapshot.id)
   {
      gameObject.SetColor({0.6f, 0.0f, 0.0f, 0.8f});
   }

   parent_.OnObjectRotated(snapshot.id);

   if (previouslySelectedPointID != Object::INVALID_ID)
   {
      const auto& restoredPoints = gameObject.GetAnimationKeypoints();
      if (std::ranges::any_of(restoredPoints, [previouslySelectedPointID](const auto& kp) {
             return kp.GetID() == previouslySelectedPointID;
          }))
      {
         parent_.HandleObjectSelected(previouslySelectedPointID, true);
      }
      else if (onSyncGizmoAfterHistory_)
      {
         onSyncGizmoAfterHistory_();
      }
   }
}

void
EditorGUI::RestoreObjectFromSnapshot(const ObjectSnapshot& snapshot)
{
   if (!currentLevel_ || currentLevel_->HasObject(snapshot.id))
   {
      return;
   }

   const auto restoredID =
      currentLevel_->AddGameObjectWithID(snapshot.type, snapshot.position, snapshot.id);
   if (restoredID == Object::INVALID_ID)
   {
      return;
   }

   ApplyObjectSnapshot(snapshot);
   ObjectAdded(restoredID);
}

void
EditorGUI::BeginObjectEdit(std::span< const Object::ID > objectIDs, std::string label,
                           bool fromGizmo, uint32_t widgetID)
{
   if (!currentLevel_ || objectIDs.empty())
   {
      return;
   }

   if (hasPendingEdit_)
   {
      CommitObjectEdit();
   }

   pendingEditIDs_.assign(objectIDs.begin(), objectIDs.end());
   pendingBeforeObjects_.clear();
   pendingBeforeObjects_.reserve(pendingEditIDs_.size());
   for (const auto id : pendingEditIDs_)
   {
      if (currentLevel_->HasObject(id))
      {
         pendingBeforeObjects_.push_back(CaptureObjectSnapshot(id));
      }
   }

   if (pendingBeforeObjects_.empty())
   {
      pendingEditIDs_.clear();
      return;
   }

   pendingEditLabel_ = std::move(label);
   pendingEditFromGizmo_ = fromGizmo;
   pendingEditWidgetID_ = widgetID;
   hasPendingEdit_ = true;
}

void
EditorGUI::CommitObjectEdit()
{
   if (!hasPendingEdit_)
   {
      return;
   }

   auto before = std::move(pendingBeforeObjects_);
   auto ids = std::move(pendingEditIDs_);
   auto label = std::move(pendingEditLabel_);

   hasPendingEdit_ = false;
   pendingEditFromGizmo_ = false;
   pendingEditWidgetID_ = 0U;
   pendingBeforeObjects_.clear();
   pendingEditIDs_.clear();
   pendingEditLabel_.clear();

   RecordObjectEdit(std::move(before), ids, std::move(label));
}

void
EditorGUI::CancelPendingObjectEdit()
{
   hasPendingEdit_ = false;
   pendingEditFromGizmo_ = false;
   pendingEditWidgetID_ = 0U;
   pendingBeforeObjects_.clear();
   pendingEditIDs_.clear();
   pendingEditLabel_.clear();
}

bool
EditorGUI::HasPendingObjectEdit() const
{
   return hasPendingEdit_;
}

bool
EditorGUI::HasPendingGizmoEdit() const
{
   return hasPendingEdit_ && pendingEditFromGizmo_;
}

void
EditorGUI::BeginWidgetEdit(std::span< const Object::ID > objectIDs, std::string_view label,
                           uint32_t widgetID)
{
   if (hasPendingEdit_ && !pendingEditFromGizmo_ && pendingEditWidgetID_ == widgetID
       && pendingEditIDs_.size() == objectIDs.size()
       && std::equal(pendingEditIDs_.begin(), pendingEditIDs_.end(), objectIDs.begin()))
   {
      return;
   }

   BeginObjectEdit(objectIDs, std::string(label), false, widgetID);
}

void
EditorGUI::FinishWidgetEditIfDiscrete()
{
   if (hasPendingEdit_ && !pendingEditFromGizmo_ && !ImGui::IsItemActive()
       && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))
   {
      CommitObjectEdit();
   }
}

void
EditorGUI::FlushPendingUIEdits()
{
   if (hasPendingEdit_ && !pendingEditFromGizmo_)
   {
      CommitObjectEdit();
   }

   if (hasPendingLightingEdit_)
   {
      hasPendingLightingEdit_ = false;
      pendingLightingWidgetID_ = 0U;
      if (currentLevel_)
      {
         RecordLevelLightingEdit(pendingBeforeLighting_, currentLevel_->GetLightingSettings(),
                                 std::move(pendingLightingLabel_));
      }
      pendingLightingLabel_.clear();
   }
}

void
EditorGUI::RecordObjectEdit(std::vector< ObjectSnapshot > before,
                            std::span< const Object::ID > afterIDs, std::string label)
{
   if (!currentLevel_ || before.empty())
   {
      return;
   }

   std::vector< ObjectSnapshot > after;
   after.reserve(afterIDs.size());
   for (const auto id : afterIDs)
   {
      if (currentLevel_->HasObject(id))
      {
         after.push_back(CaptureObjectSnapshot(id));
      }
   }

   if (before.size() != after.size() || ObjectSnapshotListsEqual(before, after))
   {
      return;
   }

   EditorAction action;
   action.kind = EditorAction::Kind::EditObjects;
   action.label = std::move(label);
   action.beforeObjects = std::move(before);
   action.afterObjects = std::move(after);
   history_.Push(std::move(action));
}

void
EditorGUI::RecordCreatedObjects(std::span< const Object::ID > objectIDs, std::string label)
{
   if (!currentLevel_ || objectIDs.empty())
   {
      return;
   }

   std::vector< ObjectSnapshot > created;
   created.reserve(objectIDs.size());
   for (const auto id : objectIDs)
   {
      if (currentLevel_->HasObject(id) && Object::GetTypeFromID(id) != ObjectType::PLAYER)
      {
         created.push_back(CaptureObjectSnapshot(id));
      }
   }

   if (created.empty())
   {
      return;
   }

   EditorAction action;
   action.kind = EditorAction::Kind::CreateObjects;
   action.label = std::move(label);
   action.afterObjects = std::move(created);
   history_.Push(std::move(action));
}

void
EditorGUI::RecordDeletedObjects(std::vector< ObjectSnapshot > snapshots, std::string label)
{
   if (snapshots.empty())
   {
      return;
   }

   EditorAction action;
   action.kind = EditorAction::Kind::DeleteObjects;
   action.label = std::move(label);
   action.beforeObjects = std::move(snapshots);
   history_.Push(std::move(action));
}

void
EditorGUI::RecordLevelLightingEdit(const renderer::LightingSettings& before,
                                   const renderer::LightingSettings& after, std::string label)
{
   if (LightingSettingsEqual(before, after))
   {
      return;
   }

   EditorAction action;
   action.kind = EditorAction::Kind::LevelLighting;
   action.label = std::move(label);
   action.beforeLighting = before;
   action.afterLighting = after;
   history_.Push(std::move(action));
}

void
EditorGUI::Undo()
{
   if (!currentLevel_ || pendingEditFromGizmo_)
   {
      return;
   }

   FlushPendingUIEdits();

   const auto* action = history_.Undo();
   if (action == nullptr)
   {
      return;
   }

   switch (action->kind)
   {
      case EditorAction::Kind::EditObjects: {
         for (const auto& snap : action->beforeObjects)
         {
            ApplyObjectSnapshot(snap);
         }
      }
      break;

      case EditorAction::Kind::CreateObjects: {
         if (onDeleteObjectForHistory_)
         {
            for (auto it = action->afterObjects.rbegin(); it != action->afterObjects.rend(); ++it)
            {
               onDeleteObjectForHistory_(it->id);
            }
         }
      }
      break;

      case EditorAction::Kind::DeleteObjects: {
         parent_.UnselectAll();
         std::vector< Object::ID > restoredIDs;
         restoredIDs.reserve(action->beforeObjects.size());
         for (const auto& snap : action->beforeObjects)
         {
            RestoreObjectFromSnapshot(snap);
            if (currentLevel_->HasObject(snap.id))
            {
               restoredIDs.push_back(snap.id);
            }
         }
         if (restoredIDs.size() == 1U)
         {
            parent_.HandleGameObjectClicked(restoredIDs.front(), false, true);
         }
         else if (restoredIDs.size() > 1U && onSelectRestoredObjects_)
         {
            for (const auto id : restoredIDs)
            {
               ObjectSelected(id, true);
            }
            onSelectRestoredObjects_(restoredIDs);
         }
      }
      break;

      case EditorAction::Kind::LevelLighting: {
         currentLevel_->SetLightingSettings(action->beforeLighting);
      }
      break;
   }

   if (currentLevel_->GetPathfinder().IsInitialized())
   {
      currentLevel_->UpdateCollisionTexture();
   }
   RecalculateCommonProperties();

   if (onSyncGizmoAfterHistory_)
   {
      onSyncGizmoAfterHistory_();
   }
}

void
EditorGUI::Redo()
{
   if (!currentLevel_ || pendingEditFromGizmo_)
   {
      return;
   }

   FlushPendingUIEdits();

   const auto* action = history_.Redo();
   if (action == nullptr)
   {
      return;
   }

   switch (action->kind)
   {
      case EditorAction::Kind::EditObjects: {
         for (const auto& snap : action->afterObjects)
         {
            ApplyObjectSnapshot(snap);
         }
      }
      break;

      case EditorAction::Kind::CreateObjects: {
         parent_.UnselectAll();
         std::vector< Object::ID > restoredIDs;
         restoredIDs.reserve(action->afterObjects.size());
         for (const auto& snap : action->afterObjects)
         {
            RestoreObjectFromSnapshot(snap);
            if (currentLevel_->HasObject(snap.id))
            {
               restoredIDs.push_back(snap.id);
            }
         }
         if (restoredIDs.size() == 1U)
         {
            parent_.HandleGameObjectClicked(restoredIDs.front(), false, true);
         }
         else if (restoredIDs.size() > 1U && onSelectRestoredObjects_)
         {
            for (const auto id : restoredIDs)
            {
               ObjectSelected(id, true);
            }
            onSelectRestoredObjects_(restoredIDs);
         }
      }
      break;

      case EditorAction::Kind::DeleteObjects: {
         if (onDeleteObjectForHistory_)
         {
            for (auto it = action->beforeObjects.rbegin(); it != action->beforeObjects.rend(); ++it)
            {
               onDeleteObjectForHistory_(it->id);
            }
         }
      }
      break;

      case EditorAction::Kind::LevelLighting: {
         currentLevel_->SetLightingSettings(action->afterLighting);
      }
      break;
   }

   if (currentLevel_->GetPathfinder().IsInitialized())
   {
      currentLevel_->UpdateCollisionTexture();
   }
   RecalculateCommonProperties();

   if (onSyncGizmoAfterHistory_)
   {
      onSyncGizmoAfterHistory_();
   }
}

bool
EditorGUI::CanUndo() const
{
   return history_.CanUndo();
}

bool
EditorGUI::CanRedo() const
{
   return history_.CanRedo();
}

std::string_view
EditorGUI::GetUndoLabel() const
{
   return history_.GetUndoLabel();
}

std::string_view
EditorGUI::GetRedoLabel() const
{
   return history_.GetRedoLabel();
}

} // namespace looper
