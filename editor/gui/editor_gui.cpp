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
   if (currentlySelectedGameObject_ != Object::INVALID_ID)
   {
      auto& objRef = parent_.GetLevel().GetGameObjectRef(currentlySelectedGameObject_);
      if (objRef.editorGroup_ != groupName)
      {
         auto& group = groups_.at(objRef.editorGroup_);
         group.erase(stl::find(group, currentlySelectedGameObject_));

         groups_.at(groupName).push_back(currentlySelectedGameObject_);
         objRef.editorGroup_ = groupName;
         stl::find_if(selectedObjects_, [this](const auto& obj) {
            return obj.ID == currentlySelectedGameObject_;
         })->group = groupName;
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

         auto& group = groups_.at(object.group);
         group.erase(stl::find(group, object.ID));

         groups_.at(groupName).push_back(object.ID);
         object.group = groupName;
         objRef.editorGroup_ = groupName;
      }
   }

   RecalculateCommonProperties();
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

   if (io.WantCaptureKeyboard)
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
   toolsWindowHeight_ = std::max(windowSize_.y / 20.0f, 64.0f);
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

   ImGui::Render();

   setScrollTo_ = {};
}

void
EditorGUI::LevelLoaded(const std::shared_ptr< Level >& loadedLevel)
{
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
   objectsInfo_[ID].selected = true;
   setScrollTo_ = ID;

   const auto& gameObject = parent_.GetLevel().GetGameObjectRef(ID);
   selectedObjects_.emplace_back(SelectedObjectInfo{
      .ID = ID,
      .collision = gameObject.GetHasCollision(),
      .layer = gameObject.GetSprite().GetRenderInfo().layer,
      .group = gameObject.editorGroup_,
   });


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
   if (currentlySelectedGameObject_ == ID)
   {
      currentlySelectedGameObject_ = Object::INVALID_ID;
      startAnimationPointSelected_ = false;
   }
   else
   {
      objectsInfo_[ID].selected = false;

      selectedObjects_.erase(stl::find_if(selectedObjects_, [ID](const auto& obj) {
         const auto& [id, collision, layer, group] = obj;
         return id == ID;
      }));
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
EditorGUI::ObjectDeleted([[maybe_unused]] Object::ID ID)
{
}

void
EditorGUI::ObjectAdded(Object::ID ID)
{
   const auto& object = static_cast< GameObject& >(parent_.GetLevel().GetObjectRef(ID));
   objectsInfo_[ID] = {
      .description =
         fmt::format("[{}] {} ({:.2f}, {:.2f})", object.GetTypeString().c_str(),
                     object.GetName().c_str(), object.GetPosition().x, object.GetPosition().y),
      .selected = true,
   };

   groups_["Default"].push_back(ID);
}

} // namespace looper
