#include "editor_gui.hpp"
#include "animatable.hpp"
#include "core/config.hpp"
#include "editor.hpp"
#include "enemy.hpp"
#include "game_object.hpp"
#include "helpers.hpp"
#include "icons.hpp"
#include "input/input_manager.hpp"
#include "player.hpp"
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
#include <functional>
#include <iterator>
#include <set>
#include <utility>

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

   commonGroup_ = {true, selectedObjects_.front().group};
   commonRenderLayer_ = {false, 0};
   commonCollision_ = {false, false};
   commonBlocksFov_ = {false, false};
   bool foundGameObject = false;

   for (const auto& [id, isEmitter, collision, blocksFov, layer, group] : selectedObjects_)
   {
      if (commonGroup_.first && group != commonGroup_.second)
      {
         commonGroup_.first = false;
      }

      if (!isEmitter)
      {
         if (!foundGameObject)
         {
            commonRenderLayer_ = {true, layer};
            commonCollision_ = {true, collision};
            commonBlocksFov_ = {true, blocksFov};
            foundGameObject = true;
         }
         else
         {
            if (commonRenderLayer_.first && layer != commonRenderLayer_.second)
            {
               commonRenderLayer_.first = false;
            }
            if (commonCollision_.first && collision != commonCollision_.second)
            {
               commonCollision_.first = false;
            }
            if (commonBlocksFov_.first && blocksFov != commonBlocksFov_.second)
            {
               commonBlocksFov_.first = false;
            }
         }
      }
   }
}

void
EditorGUI::ApplyGroups(const GroupSnapshot& snapshot)
{
   snapshot.ApplyTo(groupNames_, groups_);
   for (const auto& [id, group] : snapshot.memberships)
   {
      currentLevel_->SetEntityEditorGroup(id, group);
   }
   for (auto& selected : selectedObjects_)
   {
      selected.group = currentLevel_->GetEntityEditorGroup(selected.ID);
   }
   if (std::ranges::find(groupNames_, filterGroup_) == groupNames_.end())
   {
      filterGroup_ = "All";
   }
   selectedGroup_.clear();
   renameGroupPushed_ = false;
   RecalculateCommonProperties();
}

void
EditorGUI::ChangeGroups(std::vector< std::string > names, std::span< const Object::ID > ids,
                        const std::string& destination, std::string label)
{
   FlushPendingUIEdits();
   EditorAction action;
   action.kind = EditorAction::Kind::Groups;
   action.label = std::move(label);
   action.beforeGroups.names = groupNames_;
   action.afterGroups.names = std::move(names);
   for (const auto id : ids)
   {
      const auto& group = currentLevel_->GetEntityEditorGroup(id);
      if (group != destination)
      {
         action.beforeGroups.memberships.emplace_back(id, group);
         action.afterGroups.memberships.emplace_back(id, destination);
      }
   }
   if (action.beforeGroups != action.afterGroups)
   {
      ApplyGroups(action.afterGroups);
      history_.Push(std::move(action));
   }
}

void
EditorGUI::UpdateGroupForSelection(const std::string& groupName)
{
   auto names = groupNames_;
   const bool create = std::ranges::find(names, groupName) == names.end();
   if (create)
   {
      names.push_back(groupName);
   }
   const auto ids =
      TransformTargets(currentlySelectedGameObject_, parent_.GetSelectedObjects(), false);
   ChangeGroups(std::move(names), ids, groupName, create ? "Create Group" : "Change Group");
}

void
EditorGUI::DeleteGroup(const std::string& groupName)
{
   auto names = groupNames_;
   std::erase(names, groupName);
   ChangeGroups(std::move(names), groups_[groupName], "Default", "Delete Group");
   parent_.UnselectAll();
}

void
EditorGUI::RenameGroup(const std::string& oldName, const std::string& newName)
{
   auto names = groupNames_;
   std::ranges::replace(names, oldName, newName);
   ChangeGroups(std::move(names), groups_[oldName], newName, "Rename Group");
}

namespace {
bool
DrawGroupName(std::string& input, const std::vector< std::string >& names)
{
   constexpr size_t maxLength = 128U;
   input.resize(maxLength);
   ImGui::InputText("##NewGroupName", input.data(), input.size());
   input.resize(std::char_traits< char >::length(input.c_str()));
   return input.find_first_not_of(" \t") != std::string::npos && input != "All"
          && std::ranges::find(names, input) == names.end();
}
} // namespace

void
EditorGUI::CreateNewGroup()
{
   const auto halfSize = windowSize_ / 2.0f;
   const float modalW = 300.0f * uiScale_;
   const float modalH = 140.0f * uiScale_;

   ImGui::SetNextWindowPos({halfSize.x - (modalW / 2.0f), halfSize.y - (modalH / 2.0f)});
   ImGui::SetNextWindowSize({modalW, modalH});
   ImGui::Begin("Create New Group", nullptr, ImGuiWindowFlags_NoResize);

   ImGui::Text("Name:");
   ImGui::Dummy(ImVec2(2.0f * uiScale_, 0.0f));
   ImGui::SameLine();
   ImGui::SetNextItemWidth(ImGui::GetWindowWidth() * 0.6f);

   if (ImGui::IsWindowAppearing())
   {
      groupNameInput_ = "New Group";
   }
   const bool valid = DrawGroupName(groupNameInput_, groupNames_);

   ImGui::Dummy(ImVec2(0.0f, 5.0f * uiScale_));
   ImGui::Dummy(ImVec2(ImGui::GetWindowWidth() / 10.0f, 0.0f));
   ImGui::SameLine();

   ImGui::BeginDisabled(!valid);
   if (ImGui::Button("Create", {ImGui::GetWindowWidth() / 3.0f, 35.0f * uiScale_}))
   {
      newGroupPushed_ = false;
      UpdateGroupForSelection(groupNameInput_);
   }
   ImGui::EndDisabled();

   ImGui::SameLine();
   ImGui::Dummy(ImVec2(2.0f * uiScale_, 0.0f));
   ImGui::SameLine();
   if (ImGui::Button("Cancel", {ImGui::GetWindowWidth() / 3.0f, 35.0f * uiScale_}))
   {
      newGroupPushed_ = false;
   }

   ImGui::End();
}

void
EditorGUI::EditGroup(const std::string& oldName)
{
   const auto halfSize = windowSize_ / 2.0f;
   const float modalW = 300.0f * uiScale_;
   const float modalH = 140.0f * uiScale_;

   ImGui::SetNextWindowPos({halfSize.x - (modalW / 2.0f), halfSize.y - (modalH / 2.0f)});
   ImGui::SetNextWindowSize({modalW, modalH});
   ImGui::Begin("Edit Group", nullptr, ImGuiWindowFlags_NoResize);

   ImGui::Text("Name:");
   ImGui::Dummy(ImVec2(2.0f * uiScale_, 0.0f));
   ImGui::SameLine();
   ImGui::SetNextItemWidth(ImGui::GetWindowWidth() * 0.6f);

   const bool valid = DrawGroupName(groupNameInput_, groupNames_);

   ImGui::Dummy(ImVec2(0.0f, 5.0f * uiScale_));
   ImGui::Dummy(ImVec2(ImGui::GetWindowWidth() / 10.0f, 0.0f));
   ImGui::SameLine();

   ImGui::BeginDisabled(!valid);
   if (ImGui::Button("Rename", {ImGui::GetWindowWidth() / 3.0f, 35.0f * uiScale_}))
   {
      RenameGroup(oldName, groupNameInput_);
   }
   ImGui::EndDisabled();

   ImGui::SameLine();
   ImGui::Dummy(ImVec2(2.0f * uiScale_, 0.0f));
   ImGui::SameLine();
   if (ImGui::Button("Cancel", {ImGui::GetWindowWidth() / 3.0f, 35.0f * uiScale_}))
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

   const auto& windowRef = parent_.GetWindow();
   const auto fbScaleVec = windowRef.GetFramebufferScale();
   uiScale_ = ComputeUIScale(glm::vec2(windowRef.GetSize()), windowRef.GetContentScale(),
                             fbScaleVec, GetConfig().editorDisplay.uiScale);
   const float fbScale = std::max({fbScaleVec.x, fbScaleVec.y, 1.0f});

   SetStyle();
   ImGui::GetStyle().ScaleAllSizes(uiScale_);

   PrepareResources(uiScale_, fbScale);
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

   windowWidth_ = std::max(windowSize_.x / 7.0f, 260.0f * uiScale_);
   toolsWindowHeight_ = std::max(windowSize_.y / 14.0f, 96.0f * uiScale_);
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
   hasPendingFogOfWarEdit_ = false;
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

   for (const auto& emitter : currentLevel_->GetEmitters())
   {
      objectsInfo_[emitter.GetID()] = {
         .description =
            fmt::format("[{}] {} ({:.2f}, {:.2f})", emitter.GetTypeString().c_str(),
                        emitter.GetName().c_str(), emitter.GetPosition().x,
                        emitter.GetPosition().y),
         .selected = false,
      };

      groups_[emitter.editorGroup_].emplace_back(emitter.GetID());
   }

   LoadConfigFile();
}

void
EditorGUI::LevelUnloaded()
{
   CancelPendingObjectEdit();
   hasPendingLightingEdit_ = false;
   hasPendingFogOfWarEdit_ = false;
   history_.Clear();

   currentlySelectedGameObject_ = Object::INVALID_ID;
   setScrollTo_ = Object::INVALID_ID;
   selectedObjects_.clear();
   objectsInfo_.clear();
   groups_.clear();
   groupNames_ = {"Create New", "Default"};
   newGroupPushed_ = false;
   renameGroupPushed_ = false;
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

   const bool isEmitter = Object::GetTypeFromID(ID) == ObjectType::EMITTER;
   const bool hasCollision =
      isEmitter ? false : parent_.GetLevel().GetGameObjectRef(ID).GetHasCollision();
   const bool blocksFov =
      isEmitter ? false : parent_.GetLevel().GetGameObjectRef(ID).GetBlocksFov();
   const int32_t layer =
      isEmitter ? 0 : parent_.GetLevel().GetGameObjectRef(ID).GetSprite().GetRenderInfo().layer;
   const auto& group = parent_.GetLevel().GetEntityEditorGroup(ID);

   if (const auto selIt =
          stl::find_if(selectedObjects_, [ID](const auto& obj) { return obj.ID == ID; });
       selIt == selectedObjects_.end())
   {
      selectedObjects_.emplace_back(SelectedObjectInfo{
         .ID = ID,
         .isEmitter = isEmitter,
         .collision = hasCollision,
         .blocksFov = blocksFov,
         .layer = layer,
         .group = group,
      });
   }
   else
   {
      selIt->isEmitter = isEmitter;
      selIt->collision = hasCollision;
      selIt->blocksFov = blocksFov;
      selIt->layer = layer;
      selIt->group = group;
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

      case ObjectType::EMITTER: {
         const auto& emitter = static_cast< const Emitter& >(object);

         objectsInfo_[ID].description = fmt::format(
            "[{}] {} ({:.2f}, {:.2f})", emitter.GetTypeString().c_str(), emitter.GetName().c_str(),
            emitter.GetPosition().x, emitter.GetPosition().y);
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
   const bool isSelected =
      (currentlySelectedGameObject_ == ID)
      || std::ranges::any_of(selectedObjects_, [ID](const auto& sel) { return sel.ID == ID; });

   const auto pos = parent_.GetLevel().GetEntityPosition(ID);
   const auto& name = parent_.GetLevel().GetEntityName(ID);
   const auto typeStr = Object::GetTypeString(ID);

   objectsInfo_[ID] = {
      .description = fmt::format("[{}] {} ({:.2f}, {:.2f})", typeStr.c_str(), name.c_str(), pos.x,
                                 pos.y),
      .selected = isSelected,
   };

   const auto& rawGroup = parent_.GetLevel().GetEntityEditorGroup(ID);
   const auto& groupName = rawGroup.empty() ? std::string("Default") : rawGroup;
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

std::vector< ObjectSnapshot >
EditorGUI::CaptureObjects(std::span< const Object::ID > ids) const
{
   std::vector< ObjectSnapshot > snapshots;
   snapshots.reserve(ids.size());
   std::ranges::transform(ids, std::back_inserter(snapshots),
                          [this](const auto id) { return CaptureObjectSnapshot(id); });
   return snapshots;
}

ObjectSnapshot
EditorGUI::CaptureObjectSnapshot(Object::ID id) const
{
   ObjectSnapshot snap;
   if (!currentLevel_ || !currentLevel_->HasObject(id))
   {
      return snap;
   }

   if (Object::GetTypeFromID(id) == ObjectType::EMITTER)
   {
      const auto& emitter = currentLevel_->GetEmitterRef(id);
      snap.id = emitter.GetID();
      snap.type = ObjectType::EMITTER;
      snap.name = emitter.GetName();
      snap.position = emitter.GetPosition();
      snap.size = emitter.GetSize();
      snap.rotation = emitter.GetRotation();
      snap.editorGroup = emitter.editorGroup_;
      snap.emitterSpec = emitter.GetSpec();
      return snap;
   }

   const auto& gameObject = currentLevel_->GetGameObjectRef(id);
   snap.id = gameObject.GetID();
   snap.type = gameObject.GetType();
   snap.name = gameObject.GetName();
   snap.CapturePath(gameObject, gameObject.GetPosition(), gameObject.GetSprite().GetRotation(),
                    parent_.GetPreviewInitialRotation(id));
   snap.size = gameObject.GetSprite().GetSize();
   snap.baseTexture = gameObject.GetBaseTextureName();
   snap.atlasFrame = gameObject.GetAtlasFrame();
   snap.spriteAnimation = gameObject.GetSpriteAnimationConfig();
   snap.lighting = gameObject.GetSprite().GetLightingMaterial();
   snap.attachedEmitters = gameObject.GetEmitterSpecs();
   snap.renderLayer = gameObject.GetSprite().GetRenderInfo().layer;
   snap.hasCollision = gameObject.GetHasCollision();
   snap.blocksFov = gameObject.GetBlocksFov();
   snap.editorGroup = gameObject.editorGroup_;
   if (gameObject.GetType() == ObjectType::ENEMY)
   {
      snap.enemyWeapon = dynamic_cast< const Enemy& >(gameObject).GetWeaponType();
   }
   else if (gameObject.GetType() == ObjectType::PLAYER)
   {
      snap.playerWeapons = dynamic_cast< const Player& >(gameObject).GetWeapons();
   }
   return snap;
}

void
EditorGUI::ApplyObjectSnapshot(const ObjectSnapshot& snapshot)
{
   if (!currentLevel_ || !currentLevel_->HasObject(snapshot.id))
   {
      return;
   }

   if (snapshot.type == ObjectType::EMITTER)
   {
      auto& emitter = currentLevel_->GetEmitterRef(snapshot.id);
      emitter.SetSpec(snapshot.emitterSpec);
      emitter.SetName(snapshot.name);
      emitter.SetPosition(snapshot.position);
      emitter.SetSize(snapshot.size);
      emitter.Rotate(snapshot.rotation);

      if (emitter.editorGroup_ != snapshot.editorGroup)
      {
         if (const auto oldGroupIt = groups_.find(emitter.editorGroup_);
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
         emitter.editorGroup_ = newGroup;
      }

      ObjectUpdated(snapshot.id);

      if (const auto selIt = stl::find_if(
             selectedObjects_, [id = snapshot.id](const auto& sel) { return sel.ID == id; });
          selIt != selectedObjects_.end())
      {
         selIt->isEmitter = true;
         selIt->group = emitter.editorGroup_;
      }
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

   {
      const auto currentEmitters = gameObject.GetEmitterSpecs();
      bool emittersChanged = currentEmitters.size() != snapshot.attachedEmitters.size();
      for (size_t i = 0; !emittersChanged && i < currentEmitters.size(); ++i)
      {
         if (!EmitterSpecsEqual(currentEmitters.at(i), snapshot.attachedEmitters.at(i)))
         {
            emittersChanged = true;
         }
      }
      if (emittersChanged)
      {
         gameObject.SetEmitterSpecs(snapshot.attachedEmitters);
      }
   }

   if (gameObject.GetHasCollision() != snapshot.hasCollision)
   {
      gameObject.SetHasCollision(snapshot.hasCollision);
   }

   if (gameObject.GetBlocksFov() != snapshot.blocksFov)
   {
      gameObject.SetBlocksFov(snapshot.blocksFov);
   }

   if (gameObject.GetType() == ObjectType::ENEMY)
   {
      auto& enemy = dynamic_cast< Enemy& >(gameObject);
      if (enemy.GetWeaponType() != snapshot.enemyWeapon)
      {
         enemy.EquipWeapon(snapshot.enemyWeapon);
      }
   }
   else if (gameObject.GetType() == ObjectType::PLAYER)
   {
      auto& player = dynamic_cast< Player& >(gameObject);
      if (player.GetWeapons() != snapshot.playerWeapons)
      {
         player.ConfigureWeapons(snapshot.playerWeapons);
      }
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

   snapshot.RestorePath(gameObject, gameObject.GetForwardAngleOffset());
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
      selIt->blocksFov = gameObject.GetBlocksFov();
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

   auto before = std::exchange(pendingBeforeObjects_, {});
   const auto ids = std::exchange(pendingEditIDs_, {});
   auto label = std::exchange(pendingEditLabel_, {});

   hasPendingEdit_ = false;
   pendingEditFromGizmo_ = false;
   pendingEditWidgetID_ = 0U;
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
      auto label = std::exchange(pendingLightingLabel_, {});
      if (currentLevel_)
      {
         RecordLevelLightingEdit(pendingBeforeLighting_, currentLevel_->GetLightingSettings(),
                                 std::move(label));
      }
   }

   if (hasPendingFogOfWarEdit_)
   {
      hasPendingFogOfWarEdit_ = false;
      pendingFogOfWarWidgetID_ = 0U;
      auto label = std::exchange(pendingFogOfWarLabel_, {});
      if (currentLevel_)
      {
         RecordLevelFogOfWarEdit(pendingBeforeFogOfWar_, currentLevel_->GetFogOfWarSettings(),
                                 std::move(label));
      }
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
EditorGUI::RecordLevelFogOfWarEdit(const renderer::FogOfWarSettings& before,
                                   const renderer::FogOfWarSettings& after, std::string label)
{
   if (renderer::FogOfWarSettingsEqual(before, after))
   {
      return;
   }

   EditorAction action;
   action.kind = EditorAction::Kind::LevelFogOfWar;
   action.label = std::move(label);
   action.beforeFogOfWar = before;
   action.afterFogOfWar = after;
   history_.Push(std::move(action));
}

void
EditorGUI::Undo()
{
   ReplayHistory(true);
}

void
EditorGUI::Redo()
{
   ReplayHistory(false);
}

void
EditorGUI::ReplayHistory(bool undo)
{
   if (!currentLevel_ || pendingEditFromGizmo_)
   {
      return;
   }

   FlushPendingUIEdits();
   const auto* action = undo ? history_.Undo() : history_.Redo();
   if (action == nullptr)
   {
      return;
   }

   switch (action->kind)
   {
      case EditorAction::Kind::EditObjects: {
         for (const auto& snap : undo ? action->beforeObjects : action->afterObjects)
         {
            ApplyObjectSnapshot(snap);
         }
      }
      break;

      case EditorAction::Kind::CreateObjects:
      case EditorAction::Kind::DeleteObjects: {
         const bool created = action->kind == EditorAction::Kind::CreateObjects;
         const auto& objects = created ? action->afterObjects : action->beforeObjects;
         if (undo == created)
         {
            if (onDeleteObjectForHistory_)
            {
               std::ranges::for_each(objects.rbegin(), objects.rend(),
                                     std::ref(onDeleteObjectForHistory_), &ObjectSnapshot::id);
            }
            break;
         }

         parent_.UnselectAll();
         std::vector< Object::ID > restoredIDs;
         restoredIDs.reserve(objects.size());
         for (const auto& snap : objects)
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

      case EditorAction::Kind::Groups: {
         ApplyGroups(undo ? action->beforeGroups : action->afterGroups);
      }
      break;

      case EditorAction::Kind::LevelLighting: {
         currentLevel_->SetLightingSettings(undo ? action->beforeLighting : action->afterLighting);
      }
      break;

      case EditorAction::Kind::LevelFogOfWar: {
         currentLevel_->SetFogOfWarSettings(undo ? action->beforeFogOfWar : action->afterFogOfWar);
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
