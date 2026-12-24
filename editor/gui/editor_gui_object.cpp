#include "animatable.hpp"
#include "editor.hpp"
#include "editor_gui.hpp"
#include "enemy.hpp"
#include "game_object.hpp"
#include "helpers.hpp"
#include "icons.hpp"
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

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>


namespace looper {

namespace {
std::unordered_map< renderer::TextureID, VkDescriptorSet > textureDescriptors = {};

VkDescriptorSet
GetDescriptor(renderer::TextureID id, VkDescriptorPool descriptorPool,
              VkDescriptorSetLayout descriptorSetLayout)
{
   const auto desc = textureDescriptors.find(id);

   VkDescriptorSet descriptor{};
   if (desc != textureDescriptors.end())
   {
      descriptor = desc->second;
   }
   else
   {
      auto [view, sampler] = renderer::TextureLibrary::GetTexture(id)->GetImageViewAndSampler();
      descriptor = renderer::Texture::CreateDescriptorSet(sampler, view,
                                                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                                          descriptorPool, descriptorSetLayout);

      textureDescriptors[id] = descriptor;
   }

   return descriptor;
}

struct PlayerLoadoutPreset
{
   const char* label = "";
   std::vector< std::string > weapons;
};

const std::vector< PlayerLoadoutPreset >&
GetPlayerLoadoutPresets()
{
   static const std::vector< PlayerLoadoutPreset > presets = {
      {.label = "Unarmed", .weapons = {}},
      {.label = "Kestrel", .weapons = {"Kestrel"}},
      {.label = "Mastiff", .weapons = {"Mastiff"}},
      {.label = "Kestrel + Mastiff", .weapons = {"Kestrel", "Mastiff"}},
      {.label = "Mastiff + Kestrel", .weapons = {"Mastiff", "Kestrel"}},
   };
   return presets;
}

std::string
FormatPlayerLoadoutLabel(const std::vector< std::string >& weapons)
{
   if (weapons.empty())
   {
      return "Unarmed";
   }
   std::string label;
   for (size_t i = 0; i < weapons.size(); ++i)
   {
      if (i > 0U)
      {
         label += " + ";
      }
      label += weapons.at(i);
   }
   return label;
}

std::string
FormatWeaponSummary(WeaponType weaponType)
{
   if (weaponType == WeaponType::NONE)
   {
      return "Melee only (no ranged attack)";
   }
   const auto& spec = GetWeaponSpec(weaponType);
   return fmt::format("{} | {} | {} rd | {} dmg", AmmoTypeToName(spec.ammoType),
                      (spec.fireMode == FireMode::AUTOMATIC) ? "Auto" : "Semi-Auto",
                      spec.magazineSize, spec.damage);
}
} // namespace

void
EditorGUI::RenderSelectedObjectsMenu()
{
   ImGui::SetNextWindowPos({windowSize_.x - windowWidth_, 0});
   ImGui::SetNextWindowSize(ImVec2(windowWidth_, gameObjectWindowHeight_));
   ImGui::Begin("Selected Objects");
   ImGui::SetNextItemOpen(true);

   ImGui::BeginChild("Selected Objects", {0, 200.0f * uiScale_}, true);

   const auto& gameObjects = parent_.GetSelectedObjects();

   for (const auto& object : gameObjects)
   {
      const auto& objectInfo = objectsInfo_.at(object);

      if (ImGui::Selectable(objectInfo.description.c_str(),
                            currentlySelectedGameObject_ != Object::INVALID_ID
                               ? currentlySelectedGameObject_ == object
                               : false))
      {
         const auto& gameObject = currentLevel_->GetGameObjectRef(object);
         parent_.GetCamera().SetCameraAtPosition(gameObject.GetPosition());
         parent_.HandleGameObjectClicked(object, false, true);

         // Don't make the UI jump
         setScrollTo_ = {};
      }
   }

   ImGui::EndChild();

   if (currentlySelectedGameObject_ != Object::INVALID_ID)
   {
      RenderGameObjectContent();
   }
   else
   {
      RenderGroupSelectModifications();
   }

   ImGui::End();
}

void
EditorGUI::RenderGroupSelectModifications()
{
   if (newGroupPushed_)
   {
      CreateNewGroup();
   }

   ImGui::SetNextItemOpen(true);
   if (ImGui::CollapsingHeader("Group Action") && ImGui::BeginTable("ObjectsTable", 3))

   {
      const auto totalWidth = ImGui::GetContentRegionAvail().x;

      ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthStretch, 0.55f * totalWidth);
      ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.35f * totalWidth);
      ImGui::TableSetupColumn("Button", ImGuiTableColumnFlags_WidthStretch, 0.10f * totalWidth);

      CreateActionRowLabel(
         "Group",
         [this] {
            FillWidth();
            if (ImGui::BeginCombo("##GroupGroup", fmt::format("{}", commonGroup_.second).c_str()))
            {
               // First one is "Create New"
               ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.0f, 0.0f, 1.0f));
               if (ImGui::Selectable(groupNames_.front().c_str()))
               {
                  newGroupPushed_ = true;
               }
               ImGui::PopStyleColor();

               auto const group =
                  std::find_if(groupNames_.begin() + 1, groupNames_.end(),
                               [](const auto& name) { return ImGui::Selectable(name.c_str()); });
               if (group != groupNames_.end())
               {
                  UpdateGroupForSelection(*group);
               }

               ImGui::EndCombo();
            }
         },
         [this] {
            if (not commonGroup_.first)
            {
               ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1.0f, 0.5f, 0.0f, 1.0f});
               ImGui::Button(ICON_FA_CIRCLE_EXCLAMATION "##GroupNotCommon");
               if (ImGui::IsItemHovered())
               {
                  ImGui::SetTooltip("Not all selcted Objects are part of the same group!");
               }
               ImGui::PopStyleColor(1);
            }
         });

      CreateActionRowLabel(
         "RenderLayer",
         [this] {
            const auto items =
               std::to_array< std::string >({"1", "2", "3", "4", "5", "6", "7", "8", "9", "10"});
            FillWidth();
            if (ImGui::BeginCombo(
                   "##GroupSetLayer",
                   (commonRenderLayer_.first ? fmt::format("{}", commonRenderLayer_.second) : "")
                      .c_str()))
            {
               for (const auto& item : items)
               {
                  if (ImGui::Selectable(item.c_str()))
                  {
                     parent_.AddToWorkQueue(
                        [item, this] {
                           const auto newLayer = std::stoi(item);
                           const auto& gameObjects = parent_.GetSelectedObjects();
                           auto before = CaptureObjects(gameObjects);
                           for (auto const object : gameObjects)
                           {
                              parent_.GetLevel()
                                 .GetGameObjectRef(object)
                                 .GetSprite()
                                 .ChangeRenderLayer(newLayer);
                           }

                           for (auto& obj : selectedObjects_)
                           {
                              obj.layer = newLayer;
                           }

                           commonRenderLayer_ = {true, newLayer};
                           RecordObjectEdit(std::move(before), gameObjects, "Change Render Layer");
                        });
                  }
               }
               ImGui::EndCombo();
            }
         },
         [this] {
            if (not commonRenderLayer_.first)
            {
               ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1.0f, 0.5f, 0.0f, 1.0f});
               ImGui::Button(ICON_FA_CIRCLE_EXCLAMATION "##LayerNotCommon");
               if (ImGui::IsItemHovered())
               {
                  ImGui::SetTooltip("Not all selcted Objects have the same layer set!");
               }
               ImGui::PopStyleColor(1);
            }
         });
      CreateActionRowLabel(
         "Has Collision",
         [this] {
            FillWidth();
            if (ImGui::Checkbox("##GroupHasCollision", &commonCollision_.second))
            {
               parent_.AddToWorkQueue([this] {
                  const auto& gameObjects = parent_.GetSelectedObjects();
                  auto before = CaptureObjects(gameObjects);
                  for (auto const object : gameObjects)
                  {
                     parent_.GetLevel().GetGameObjectRef(object).SetHasCollision(
                        commonCollision_.second);
                  }

                  for (auto& object : selectedObjects_)
                  {
                     object.collision = commonCollision_.second;
                  }
                  commonCollision_.first = true;

                  parent_.GetLevel().UpdateCollisionTexture();
                  RecordObjectEdit(std::move(before), gameObjects, "Toggle Collision");
               });
            }
         },
         [this] {
            if (not commonCollision_.first)
            {
               ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1.0f, 0.5f, 0.0f, 1.0f});
               ImGui::Button(ICON_FA_CIRCLE_EXCLAMATION "##CollisionNotCommon");
               if (ImGui::IsItemHovered())
               {
                  ImGui::SetTooltip("Not all selected Objects have the same collision set!");
               }
               ImGui::PopStyleColor(1);
            }
         });

      const auto& selectedIDs = parent_.GetSelectedObjects();
      const bool allEnemies =
         !selectedIDs.empty() && std::ranges::all_of(selectedIDs, [](Object::ID id) {
            return Object::GetTypeFromID(id) == ObjectType::ENEMY;
         });
      if (allEnemies)
      {
         const auto firstWeapon =
            dynamic_cast< const Enemy& >(currentLevel_->GetGameObjectRef(selectedIDs.front()))
               .GetWeaponType();
         const bool commonWeapon = std::ranges::all_of(selectedIDs, [&](Object::ID id) {
            return dynamic_cast< const Enemy& >(currentLevel_->GetGameObjectRef(id)).GetWeaponType()
                   == firstWeapon;
         });
         const auto previewLabel = commonWeapon ? WeaponTypeToName(firstWeapon) : std::string{};

         CreateActionRowLabel(
            "Weapon",
            [this, previewLabel] {
               FillWidth();
               if (ImGui::BeginCombo("##GroupEnemyWeapon", previewLabel.c_str()))
               {
                  static constexpr std::array< WeaponType, 3 > WEAPON_OPTIONS = {
                     WeaponType::NONE,
                     WeaponType::KESTREL,
                     WeaponType::MASTIFF,
                  };
                  for (const auto option : WEAPON_OPTIONS)
                  {
                     const auto optionName = WeaponTypeToName(option);
                     if (ImGui::Selectable(optionName.c_str()))
                     {
                        parent_.AddToWorkQueue([this, option] {
                           const auto& gameObjects = parent_.GetSelectedObjects();
                           auto before = CaptureObjects(gameObjects);
                           for (const auto object : gameObjects)
                           {
                              if (Object::GetTypeFromID(object) == ObjectType::ENEMY)
                              {
                                 dynamic_cast< Enemy& >(
                                    parent_.GetLevel().GetGameObjectRef(object))
                                    .EquipWeapon(option);
                              }
                           }
                           RecordObjectEdit(std::move(before), gameObjects, "Change Enemy Weapon");
                        });
                     }
                  }
                  ImGui::EndCombo();
               }
            },
            [commonWeapon] {
               if (!commonWeapon)
               {
                  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1.0f, 0.5f, 0.0f, 1.0f});
                  ImGui::Button(ICON_FA_CIRCLE_EXCLAMATION "##WeaponNotCommon");
                  if (ImGui::IsItemHovered())
                  {
                     ImGui::SetTooltip("Not all selected Enemies have the same weapon set!");
                  }
                  ImGui::PopStyleColor(1);
               }
            });
      }

      ImGui::EndTable();
   }


   RenderLightingControls(parent_.GetSelectedObjects());
}

void
EditorGUI::RenderLightingControls(std::span< const Object::ID > objectIDs)
{
   if (objectIDs.empty() || !ImGui::CollapsingHeader("Lighting"))
   {
      return;
   }

   if (objectIDs.size() > 1)
   {
      ImGui::TextWrapped(
         "Changes apply to all selected objects. Mixed fields have different values.");
   }

   const auto renderProperty = [this, objectIDs](const char* name, auto member, auto widget) {
      auto value =
         currentLevel_->GetGameObjectRef(objectIDs.front()).GetSprite().GetLightingMaterial()
         .*member;
      const bool mixed = std::any_of(objectIDs.begin(), objectIDs.end(), [&](Object::ID id) {
         return currentLevel_->GetGameObjectRef(id).GetSprite().GetLightingMaterial().*member
                != value;
      });
      // Keep the widget ID stable when a mixed field becomes uniform during editing.
      const auto label = fmt::format("{}{}###{}", name, mixed ? " (mixed)" : "", name);
      ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixed);
      const bool changed = widget(label.c_str(), value);
      ImGui::PopItemFlag();
      if (changed)
      {
         BeginWidgetEdit(objectIDs, fmt::format("Edit {}", name), ImGui::GetItemID());
         for (const auto id : objectIDs)
         {
            auto& sprite = currentLevel_->GetGameObjectRef(id).GetSprite();
            auto material = sprite.GetLightingMaterial();
            material.*member = value;
            sprite.SetLightingMaterial(material);
         }
         FinishWidgetEditIfDiscrete();
      }
      if (ImGui::IsItemDeactivatedAfterEdit())
      {
         FlushPendingUIEdits();
      }
   };

   renderProperty(
      "Emission color", &renderer::LightingMaterial::emissionColor,
      [](const char* label, glm::vec3& value) { return ImGui::ColorEdit3(label, &value.x); });
   renderProperty("Emission strength", &renderer::LightingMaterial::emissionStrength,
                  [](const char* label, float& value) {
                     return ImGui::DragFloat(label, &value, 0.1f, 0.0f, 100.0f, "%.2f",
                                             ImGuiSliderFlags_AlwaysClamp);
                  });
   renderProperty("Light blocking", &renderer::LightingMaterial::opacity,
                  [](const char* label, float& value) {
                     return ImGui::SliderFloat(label, &value, 0.0f, 1.0f);
                  });
   renderProperty("Receives light", &renderer::LightingMaterial::receivesLight,
                  [](const char* label, bool& value) { return ImGui::Checkbox(label, &value); });
   renderProperty("Hide sprite (light only)", &renderer::LightingMaterial::hideSprite,
                  [](const char* label, bool& value) { return ImGui::Checkbox(label, &value); });

   const bool anyEmitting = std::ranges::any_of(objectIDs, [this](Object::ID id) {
      return currentLevel_->GetGameObjectRef(id).GetSprite().GetLightingMaterial().emissionStrength
             > 0.0f;
   });
   if (!anyEmitting)
   {
      return;
   }

   ImGui::Separator();

   renderProperty("Emitter mode", &renderer::LightingMaterial::emitterMode,
                  [](const char* label, renderer::LightEmitterMode& value) {
                     constexpr std::array< renderer::LightEmitterMode, 4 > kModes = {
                        renderer::LightEmitterMode::Static,
                        renderer::LightEmitterMode::Blink,
                        renderer::LightEmitterMode::Pulse,
                        renderer::LightEmitterMode::Flicker,
                     };
                     bool changed = false;
                     const auto preview = std::string(renderer::LightEmitterModeToString(value));
                     if (ImGui::BeginCombo(label, preview.c_str()))
                     {
                        for (const auto mode : kModes)
                        {
                           const bool isSelected = (value == mode);
                           const auto itemLabel =
                              std::string(renderer::LightEmitterModeToString(mode));
                           if (ImGui::Selectable(itemLabel.c_str(), isSelected))
                           {
                              value = mode;
                              changed = true;
                           }
                           if (isSelected)
                           {
                              ImGui::SetItemDefaultFocus();
                           }
                        }
                        ImGui::EndCombo();
                     }
                     return changed;
                  });

   const bool anyBlink = std::ranges::any_of(objectIDs, [this](Object::ID id) {
      return currentLevel_->GetGameObjectRef(id).GetSprite().GetLightingMaterial().emitterMode
             == renderer::LightEmitterMode::Blink;
   });
   const bool anyWave = std::ranges::any_of(objectIDs, [this](Object::ID id) {
      const auto mode =
         currentLevel_->GetGameObjectRef(id).GetSprite().GetLightingMaterial().emitterMode;
      return mode == renderer::LightEmitterMode::Pulse
             || mode == renderer::LightEmitterMode::Flicker;
   });
   const bool anyDynamicEmitter = anyBlink || anyWave;

   if (anyBlink)
   {
      renderProperty("On duration (s)", &renderer::LightingMaterial::onDuration,
                     [](const char* label, float& value) {
                        return ImGui::DragFloat(label, &value, 0.1f, 0.0f, 60.0f, "%.2f s",
                                                ImGuiSliderFlags_AlwaysClamp);
                     });
      renderProperty("Off duration (s)", &renderer::LightingMaterial::offDuration,
                     [](const char* label, float& value) {
                        return ImGui::DragFloat(label, &value, 0.1f, 0.0f, 60.0f, "%.2f s",
                                                ImGuiSliderFlags_AlwaysClamp);
                     });
      renderProperty("Fade duration (s)", &renderer::LightingMaterial::fadeDuration,
                     [](const char* label, float& value) {
                        return ImGui::DragFloat(label, &value, 0.05f, 0.0f, 10.0f, "%.2f s",
                                                ImGuiSliderFlags_AlwaysClamp);
                     });
   }
   if (anyWave)
   {
      renderProperty("Speed (Hz)", &renderer::LightingMaterial::pulseSpeed,
                     [](const char* label, float& value) {
                        return ImGui::DragFloat(label, &value, 0.05f, 0.05f, 20.0f, "%.2f Hz",
                                                ImGuiSliderFlags_AlwaysClamp);
                     });
   }
   if (anyDynamicEmitter)
   {
      renderProperty("Min intensity", &renderer::LightingMaterial::minIntensity,
                     [](const char* label, float& value) {
                        return ImGui::SliderFloat(label, &value, 0.0f, 1.0f, "%.2f");
                     });
      renderProperty("Phase offset (s)", &renderer::LightingMaterial::phaseOffset,
                     [](const char* label, float& value) {
                        return ImGui::DragFloat(label, &value, 0.1f, -60.0f, 60.0f, "%.2f s",
                                                ImGuiSliderFlags_AlwaysClamp);
                     });
   }

   ImGui::Separator();

   renderProperty("Cone angle", &renderer::LightingMaterial::coneAngle,
                  [](const char* label, float& value) {
                     return ImGui::SliderFloat(label, &value, 1.0f, 360.0f, "%.0f deg");
                  });

   const bool anyCone = std::ranges::any_of(objectIDs, [this](Object::ID id) {
      return renderer::HasCone(
         currentLevel_->GetGameObjectRef(id).GetSprite().GetLightingMaterial());
   });
   if (anyCone)
   {
      renderProperty("Cone softness", &renderer::LightingMaterial::coneSoftness,
                     [](const char* label, float& value) {
                        return ImGui::SliderFloat(label, &value, 0.0f, 1.0f, "%.2f");
                     });
      renderProperty("Cone direction", &renderer::LightingMaterial::coneDirection,
                     [](const char* label, float& value) {
                        return ImGui::DragFloat(label, &value, 1.0f, -360.0f, 360.0f, "%.1f deg",
                                                ImGuiSliderFlags_AlwaysClamp);
                     });
      renderProperty("Light rotation", &renderer::LightingMaterial::rotationMode,
                     [](const char* label, renderer::LightRotationMode& value) {
                        constexpr std::array< renderer::LightRotationMode, 3 > kRotModes = {
                           renderer::LightRotationMode::None,
                           renderer::LightRotationMode::Spin,
                           renderer::LightRotationMode::Sweep,
                        };
                        bool changed = false;
                        const auto preview =
                           std::string(renderer::LightRotationModeToString(value));
                        if (ImGui::BeginCombo(label, preview.c_str()))
                        {
                           for (const auto mode : kRotModes)
                           {
                              const bool isSelected = (value == mode);
                              const auto itemLabel =
                                 std::string(renderer::LightRotationModeToString(mode));
                              if (ImGui::Selectable(itemLabel.c_str(), isSelected))
                              {
                                 value = mode;
                                 changed = true;
                              }
                              if (isSelected)
                              {
                                 ImGui::SetItemDefaultFocus();
                              }
                           }
                           ImGui::EndCombo();
                        }
                        return changed;
                     });

      const bool anySpin = std::ranges::any_of(objectIDs, [this](Object::ID id) {
         return currentLevel_->GetGameObjectRef(id).GetSprite().GetLightingMaterial().rotationMode
                == renderer::LightRotationMode::Spin;
      });
      const bool anySweep = std::ranges::any_of(objectIDs, [this](Object::ID id) {
         return currentLevel_->GetGameObjectRef(id).GetSprite().GetLightingMaterial().rotationMode
                == renderer::LightRotationMode::Sweep;
      });
      if (anySpin || anySweep)
      {
         renderProperty("Rotation speed", &renderer::LightingMaterial::rotationSpeed,
                        [](const char* label, float& value) {
                           return ImGui::DragFloat(label, &value, 1.0f, -720.0f, 720.0f,
                                                   "%.1f deg/s", ImGuiSliderFlags_AlwaysClamp);
                        });
      }
      if (anySweep)
      {
         renderProperty("Sweep angle", &renderer::LightingMaterial::sweepAngle,
                        [](const char* label, float& value) {
                           return ImGui::SliderFloat(label, &value, 1.0f, 180.0f, "+/- %.0f deg");
                        });
      }
      if ((anySpin || anySweep) && !anyDynamicEmitter)
      {
         renderProperty("Phase offset (s)", &renderer::LightingMaterial::phaseOffset,
                        [](const char* label, float& value) {
                           return ImGui::DragFloat(label, &value, 0.1f, -60.0f, 60.0f, "%.2f s",
                                                   ImGuiSliderFlags_AlwaysClamp);
                        });
      }
   }

   ImGui::Separator();

   renderProperty("Mounted (ignore host)", &renderer::LightingMaterial::ignoreHostOccluder,
                  [](const char* label, bool& value) { return ImGui::Checkbox(label, &value); });
   renderProperty("Light elevation", &renderer::LightingMaterial::lightElevation,
                  [](const char* label, float& value) {
                     return ImGui::SliderFloat(label, &value, 0.0f, 1.0f, "%.2f");
                  });

   const bool anyDirectLight = std::ranges::any_of(objectIDs, [this](Object::ID id) {
      return renderer::UsesDirectLightPass(
         currentLevel_->GetGameObjectRef(id).GetSprite().GetLightingMaterial());
   });
   if (anyDirectLight)
   {
      renderProperty("Light radius", &renderer::LightingMaterial::lightRadius,
                     [](const char* label, float& value) {
                        return ImGui::DragFloat(label, &value, 5.0f, 10.0f, 4000.0f, "%.0f px",
                                                ImGuiSliderFlags_AlwaysClamp);
                     });
   }
}

void
EditorGUI::RenderGameObjectContent()
{
   if (newGroupPushed_)
   {
      CreateNewGroup();
   }

   ImGui::SetNextItemOpen(true);
   if (ImGui::CollapsingHeader("Selected"))
   {
      auto& gameObject = currentLevel_->GetGameObjectRef(currentlySelectedGameObject_);

      DrawWidget("Name", [this, &gameObject] {
         auto name = gameObject.GetName();
         const auto nameLength = 20;
         name.resize(nameLength);
         if (ImGui::InputText("##Name", name.data(), nameLength))
         {
            BeginWidgetEdit({&currentlySelectedGameObject_, 1}, "Rename Object",
                            ImGui::GetItemID());
            gameObject.SetName(name);
            objectsInfo_[currentlySelectedGameObject_].description =
               fmt::format("[{}] {} ({:.2f}, {:.2f})", gameObject.GetTypeString().c_str(),
                           gameObject.GetName().c_str(), gameObject.GetPosition().x,
                           gameObject.GetPosition().y);
            FinishWidgetEditIfDiscrete();
         }
         if (ImGui::IsItemDeactivatedAfterEdit())
         {
            FlushPendingUIEdits();
         }
      });

      if (ImGui::BeginTable("ObjectTable", 2))
      {
         CreateActionRowLabel("Group", [this, &gameObject] {
            FillWidth();
            if (ImGui::BeginCombo("##ObjectGroup", gameObject.editorGroup_.c_str()))
            {
               const auto group = std::ranges::find_if(
                  groupNames_, [](const auto& name) { return ImGui::Selectable(name.c_str()); });
               if (group != groupNames_.end() && *group == "Create New")
               {
                  newGroupPushed_ = true;
               }
               else if (group != groupNames_.end())
               {
                  UpdateGroupForSelection(*group);
               }
               ImGui::EndCombo();
            }
         });

         CreateActionRowLabel("RenderLayer", [this, &gameObject] {
            const auto items =
               std::to_array< std::string >({"1", "2", "3", "4", "5", "6", "7", "8", "9", "10"});
            FillWidth();
            if (ImGui::BeginCombo(
                   "##ObjectSetLayer",
                   fmt::format("{}", gameObject.GetSprite().GetRenderInfo().layer).c_str()))
            {
               for (const auto& item : items)
               {
                  if (ImGui::Selectable(item.c_str()))
                  {
                     const auto objectID = currentlySelectedGameObject_;
                     parent_.AddToWorkQueue([objectID, item, this] {
                        if (!currentLevel_ || !currentLevel_->HasObject(objectID))
                        {
                           return;
                        }
                        const auto before = CaptureObjectSnapshot(objectID);
                        const auto newLayer = std::stoi(item);
                        currentLevel_->GetGameObjectRef(objectID).GetSprite().ChangeRenderLayer(
                           newLayer);

                        if (const auto obj = stl::find_if(
                               selectedObjects_,
                               [objectID](const auto& sel) { return sel.ID == objectID; });
                            obj != selectedObjects_.end())
                        {
                           obj->layer = newLayer;
                        }
                        RecalculateCommonProperties();
                        RecordObjectEdit({before}, {&objectID, 1}, "Change Render Layer");
                     });
                  }
               }
               ImGui::EndCombo();
            }
         });
         CreateRow("Type", fmt::format("{}", gameObject.GetTypeString()));
         CreateRow("ID", fmt::format("{}", currentlySelectedGameObject_));
         CreateActionRowLabel("Has Collision", [this, &gameObject] {
            auto collision = gameObject.GetHasCollision();
            if (ImGui::Checkbox("##Has Collision", &collision))
            {
               const auto before = CaptureObjectSnapshot(currentlySelectedGameObject_);
               gameObject.SetHasCollision(collision);
               if (const auto obj = stl::find_if(selectedObjects_,
                                                 [curID = currentlySelectedGameObject_](
                                                    const auto& sel) { return sel.ID == curID; });
                   obj != selectedObjects_.end())
               {
                  obj->collision = collision;
               }
               RecalculateCommonProperties();
               parent_.GetLevel().UpdateCollisionTexture();
               RecordObjectEdit({before}, {&currentlySelectedGameObject_, 1}, "Toggle Collision");
            }
         });

         ImGui::EndTable();
      }
   }

   BlankLine();

   ImGui::SetNextItemOpen(true);
   if (ImGui::CollapsingHeader("Transform"))
   {
      auto& gameObject = currentLevel_->GetGameObjectRef(currentlySelectedGameObject_);

      DrawWidget("Position", [&gameObject] {
         auto objectPosition = gameObject.GetSprite().GetPosition();
         ImGui::InputFloat2("##Position", &objectPosition.x);
      });

      DrawWidget("Size", [this, &gameObject] {
         auto sprite_size = gameObject.GetSprite().GetSize();
         if (ImGui::InputFloat2("##Size", &sprite_size.x))
         {
            BeginWidgetEdit({&currentlySelectedGameObject_, 1}, "Resize Object",
                            ImGui::GetItemID());
            gameObject.SetSize(sprite_size);
            parent_.GetLevel().UpdateCollisionTexture();
            FinishWidgetEditIfDiscrete();
         }
         if (ImGui::IsItemDeactivatedAfterEdit())
         {
            FlushPendingUIEdits();
         }
      });

      DrawWidget("Rotate", [this, &gameObject] {
         auto rotation = gameObject.GetSprite().GetRotation(renderer::RotationType::degrees);
         if (ImGui::InputFloat("##Rotate", &rotation,
                               glm::degrees(renderer::Sprite::ROTATION_RANGE.first),
                               glm::degrees(renderer::Sprite::ROTATION_RANGE.second)))
         {
            BeginWidgetEdit({&currentlySelectedGameObject_, 1}, "Rotate Object",
                            ImGui::GetItemID());
            gameObject.Rotate(glm::radians(rotation));
            parent_.OnObjectRotated(currentlySelectedGameObject_);
            FinishWidgetEditIfDiscrete();
         }
         if (ImGui::IsItemDeactivatedAfterEdit())
         {
            FlushPendingUIEdits();
         }
      });
   }

   BlankLine();

   ImGui::SetNextItemOpen(true);
   if (ImGui::CollapsingHeader("Texture"))
   {
      auto& gameObject = currentLevel_->GetGameObjectRef(currentlySelectedGameObject_);

      const auto sectionSize = ImGui::GetContentRegionAvail();
      const auto currentPos = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos(ImVec2(currentPos.x + (sectionSize.x / 4.0f), currentPos.y));
      const auto uvRect = gameObject.GetSprite().GetSheetUVRect();
      ImGui::Image(
         static_cast< ImTextureID >(GetDescriptor(gameObject.GetSprite().GetTexture()->GetID(),
                                                  renderer::EditorData::descriptorPool_,
                                                  renderer::EditorData::descriptorSetLayout_)),
         {glm::min(sectionSize.x, 128.0f * uiScale_), glm::min(sectionSize.x, 128.0f * uiScale_)},
         ImVec2(uvRect.x, uvRect.y), ImVec2(uvRect.z, uvRect.w));

      if (ImGui::BeginTable("TextureInfoTable", 3))
      {
         const auto totalWidth = ImGui::GetContentRegionAvail().x;

         ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthStretch, 0.20f * totalWidth);
         ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.70f * totalWidth);
         ImGui::TableSetupColumn("Button", ImGuiTableColumnFlags_WidthStretch, 0.10f * totalWidth);


         const auto& sprite = gameObject.GetSprite();
         CreateRow("Name", fmt::format("{}", sprite.GetTextureName()));
         BlankColumn();

         CreateRow("ID", fmt::format("{}", sprite.GetTexture()->GetID()));
         BlankColumn();

         CreateActionRowLabel(
            "File",
            [&gameObject] {
               const auto& sprite = gameObject.GetSprite();

               FillWidth();
               ImGui::InputText("##Texture", sprite.GetTextureName().data(),
                                sprite.GetTextureName().size(), ImGuiInputTextFlags_ReadOnly);
            },
            [this] {
               if (ImGui::Button(ICON_FA_PENCIL "##ChangeTextureButton"))
               {
                  const auto objectID = currentlySelectedGameObject_;
                  parent_.AddToWorkQueue([this, objectID] {
                     auto const textureName = FileManager::FileDialog(
                        IMAGES_DIR, {{"PNG texture", "png"}, {"JPEG texture", "jpg"}}, false);
                     ImGui::GetIO().ClearEventsQueue();
                     ImGui::GetIO().ClearInputKeys();
                     parent_.GetWindow().MakeFocus();
                     if (!textureName.empty() && currentLevel_
                         && currentLevel_->HasObject(objectID))
                     {
                        const auto before = CaptureObjectSnapshot(objectID);
                        currentLevel_->GetGameObjectRef(objectID).SetBaseTexture(textureName);
                        RecordObjectEdit({before}, {&objectID, 1}, "Change Texture");
                     }
                  });
               }
            }

         );
         ImGui::EndTable();
      }
   }

   RenderLightingControls({&currentlySelectedGameObject_, 1});

   {
      auto& gameObject = currentLevel_->GetGameObjectRef(currentlySelectedGameObject_);
      RenderSpriteAnimationControls(gameObject);
      const auto objType = gameObject.GetType();
      if (objType == ObjectType::ENEMY || objType == ObjectType::PLAYER)
      {
         RenderCombatControls(gameObject);
      }
   }

   const auto selectedObjType = Object::GetTypeFromID(currentlySelectedGameObject_);
   if (selectedObjType == ObjectType::ENEMY || selectedObjType == ObjectType::OBJECT)
   {
      auto& baseObject = currentLevel_->GetObjectRef(currentlySelectedGameObject_);
      auto& animatable = dynamic_cast< Animatable& >(baseObject);
      auto& enemyGameObject = dynamic_cast< GameObject& >(baseObject);

      BlankLine();

      if (selectedObjType == ObjectType::ENEMY || animatable.HasAnimation())
      {
         ImGui::SetNextItemOpen(true);
      }
      if (ImGui::CollapsingHeader("Animation"))
      {
         DrawWidget("Type", [this, &animatable] {
            if (ImGui::RadioButton("Loop", animatable.GetAnimationType()
                                              == Animatable::ANIMATION_TYPE::LOOP))
            {
               const auto before = CaptureObjectSnapshot(currentlySelectedGameObject_);
               animatable.SetAnimationType(Animatable::ANIMATION_TYPE::LOOP);
               RecordObjectEdit({before}, {&currentlySelectedGameObject_, 1},
                                "Change Animation Type");
            }

            ImGui::SameLine();
            if (ImGui::RadioButton("Reversal", animatable.GetAnimationType()
                                                  == Animatable::ANIMATION_TYPE::REVERSABLE))
            {
               const auto before = CaptureObjectSnapshot(currentlySelectedGameObject_);
               animatable.SetAnimationType(Animatable::ANIMATION_TYPE::REVERSABLE);
               RecordObjectEdit({before}, {&currentlySelectedGameObject_, 1},
                                "Change Animation Type");
            }
         });

         bool animationVisible = animatable.GetRenderAnimationSteps(); // NOLINT
         if (ImGui::Checkbox("Animation points visible", &animationVisible))
         {
            parent_.SetRenderAnimationPoints(animationVisible);
         }

         const bool hasAnimation = animatable.HasAnimation();
         ImGui::BeginDisabled(!hasAnimation);

         const bool isAnimated = parent_.IsObjectAnimated(currentlySelectedGameObject_);
         if (ImGui::Button(isAnimated ? "Pause##PathAnimPlay" : "Play##PathAnimPlay"))
         {
            parent_.ToggleAnimateObject(currentlySelectedGameObject_);
         }

         ImGui::SameLine();
         if (ImGui::Button("Reset##PathAnimReset"))
         {
            parent_.ResetObjectAnimation(currentlySelectedGameObject_);
         }

         const auto animationDuration =
            time::Timer::ConvertToMs(animatable.GetAnimationDuration()).count();
         auto timer = animationDuration > 0.0f
                         ? std::clamp(animatable.GetTotalTimeElapsed().count(), 0.0f,
                                      animationDuration)
                         : 0.0f;

         if (ImGui::SliderFloat("##PathAnimTimer", &timer, 0.0f, animationDuration, "%.3f ms"))
         {
            parent_.SetObjectAnimationTime(currentlySelectedGameObject_,
                                           time::milliseconds(timer));
         }

         ImGui::EndDisabled();

         const auto selectedID = parent_.GetSelectedEditorObject();
         if (Object::GetTypeFromID(selectedID) == ObjectType::ANIMATION_POINT)
         {
            startAnimationPointSelected_ = false;
         }

         auto const formatPointOptions = [](const AnimationPoint& point) {
            std::string suffix;
            if (point.m_pauseDuration.count() > 0.0f)
            {
               suffix += fmt::format(" | Pause {:.1f}s", point.m_pauseDuration.count());
            }
            if (point.m_rotationMode != AnimationPoint::RotationMode::None)
            {
               const auto* modeTag =
                  (point.m_rotationMode == AnimationPoint::RotationMode::Relative) ? "Rot"
                                                                                   : "Face";
               if (point.m_rotationDuration.count() > 0.0f)
               {
                  suffix += fmt::format(" | {} {:.0f}deg ({:.1f}s)", modeTag, point.m_rotation,
                                        point.m_rotationDuration.count());
               }
               else
               {
                  suffix += fmt::format(" | {} {:.0f}deg", modeTag, point.m_rotation);
               }
            }
            return suffix;
         };

         auto& animationPoints = animatable.GetAnimationKeypoints();
         auto newNodePosition = enemyGameObject.GetPosition();
         ImGui::BeginChild("Animation Points", {0, 120.0f * uiScale_}, true);
         if (ImGui::BeginTable("AnimationPointTable", 2))
         {
            auto const contentWidth = ImGui::GetContentRegionAvail().x;
            ImGui::TableSetupColumn("Column 1", ImGuiTableColumnFlags_WidthStretch,
                                    contentWidth * 0.95f);
            ImGui::TableSetupColumn("Column 2", ImGuiTableColumnFlags_WidthStretch,
                                    contentWidth * 0.05f);

            // Row 0: modifiable start (first) animation point
            {
               const auto& startNode = animatable.GetStartAnimationPoint();
               const auto startLabel =
                  fmt::format("[0] Start{}", formatPointOptions(startNode));
               ImGui::TableNextRow();
               ImGui::TableNextColumn();
               if (ImGui::Selectable(startLabel.c_str(), startAnimationPointSelected_))
               {
                  if (Object::GetTypeFromID(selectedID) == ObjectType::ANIMATION_POINT)
                  {
                     parent_.ActionOnObject(
                        Editor::ACTION::UNSELECT,
                        parent_.GetEditorObjectRefByLinkedID(selectedID).GetID());
                  }
                  parent_.GetCamera().SetCameraAtPosition(animatable.GetAnimationStartLocation());
                  parent_.SetRenderAnimationPoints(true);
                  startAnimationPointSelected_ = true;
               }
               ImGui::TableNextColumn();
            }

            for (uint32_t i = 0; i < animationPoints.size(); ++i) // NOLINT
            {
               const auto& node = animationPoints.at(i);
               const auto label = fmt::format("[{}] {:.1f}s{}", i + 1U, node.m_timeDuration.count(),
                                              formatPointOptions(node));

               ImGui::TableNextRow();
               ImGui::TableNextColumn();
               if (ImGui::Selectable(label.c_str(), node.GetID() == selectedID))
               {
                  startAnimationPointSelected_ = false;
                  parent_.SelectAnimationPoint(node);
               }
               ImGui::TableNextColumn();

               ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1.0f, 0.0f, 0.0f, 1.0f});
               if (ImGui::Selectable(fmt::format("{}##{}", ICON_FA_XMARK, i).c_str()))
               {
                  parent_.AddToWorkQueue([this, nodeID = node.GetID()] {
                     parent_.ActionOnObject(Editor::ACTION::REMOVE, nodeID);
                  });
               }
               ImGui::PopStyleColor(1);

               newNodePosition = node.m_end;
            }
            ImGui::EndTable();
         }

         if (ImGui::Button("New"))
         {
            parent_.AddToWorkQueue(
               [this, newNodePosition] { parent_.AddAnimationPoint(newNodePosition); });
         }
         ImGui::EndChild();

         auto const renderPauseAndRotationControls = [this](AnimationPoint& point,
                                                            Object::ID parentObjID,
                                                            Object::ID linkedEditorObjID) {
            DrawWidget("Pause (s)", [this, &point, parentObjID] {
               auto pauseSeconds = point.m_pauseDuration.count();
               if (ImGui::DragFloat("##PauseDuration", &pauseSeconds, 0.1f, 0.0f, 60.0f, "%.2f s"))
               {
                  BeginWidgetEdit({&parentObjID, 1}, "Edit Animation Pause", ImGui::GetItemID());
                  point.m_pauseDuration = time::seconds(std::max(0.0f, pauseSeconds));
                  parent_.UpdateAnimationData(parentObjID);
                  FinishWidgetEditIfDiscrete();
               }
               if (ImGui::IsItemDeactivatedAfterEdit())
               {
                  FlushPendingUIEdits();
               }
            });

            DrawWidget("Rotation", [this, &point, parentObjID] {
               constexpr std::array< AnimationPoint::RotationMode, 3 > kRotationModes = {
                  AnimationPoint::RotationMode::None,
                  AnimationPoint::RotationMode::Relative,
                  AnimationPoint::RotationMode::Absolute,
               };
               const auto currentLabel =
                  std::string(AnimationPoint::RotationModeToString(point.m_rotationMode));
               if (ImGui::BeginCombo("##RotationMode", currentLabel.c_str()))
               {
                  for (const auto mode : kRotationModes)
                  {
                     const bool isSelected = (point.m_rotationMode == mode);
                     const auto modeLabel = std::string(AnimationPoint::RotationModeToString(mode));
                     if (ImGui::Selectable(modeLabel.c_str(), isSelected))
                     {
                        const auto before = CaptureObjectSnapshot(parentObjID);
                        point.m_rotationMode = mode;
                        parent_.UpdateAnimationData(parentObjID);
                        RecordObjectEdit({before}, {&parentObjID, 1},
                                         "Change Animation Rotation Mode");
                     }
                     if (isSelected)
                     {
                        ImGui::SetItemDefaultFocus();
                     }
                  }
                  ImGui::EndCombo();
               }
            });

            if (point.m_rotationMode != AnimationPoint::RotationMode::None)
            {
               const auto* angleLabel =
                  (point.m_rotationMode == AnimationPoint::RotationMode::Relative) ? "Delta (deg)"
                                                                                   : "Angle (deg)";
               DrawWidget(angleLabel, [this, &point, parentObjID, linkedEditorObjID] {
                  auto rotationDeg = point.m_rotation;
                  if (ImGui::DragFloat("##RotationAngle", &rotationDeg, 1.0f, -360.0f, 360.0f,
                                       "%.1f deg"))
                  {
                     BeginWidgetEdit({&parentObjID, 1}, "Edit Animation Rotation",
                                     ImGui::GetItemID());
                     point.m_rotation = rotationDeg;
                     if (linkedEditorObjID != Object::INVALID_ID)
                     {
                        parent_.GetEditorObjectRefByLinkedID(linkedEditorObjID)
                           .GetSprite()
                           .Rotate(rotationDeg, renderer::RotationType::degrees);
                     }
                     parent_.UpdateAnimationData(parentObjID);
                     FinishWidgetEditIfDiscrete();
                  }
                  if (ImGui::IsItemDeactivatedAfterEdit())
                  {
                     FlushPendingUIEdits();
                  }
               });

               DrawWidget("Rotate (s)", [this, &point, parentObjID] {
                  auto rotSeconds = point.m_rotationDuration.count();
                  if (ImGui::DragFloat("##RotationDuration", &rotSeconds, 0.1f, 0.0f, 60.0f,
                                       "%.2f s"))
                  {
                     BeginWidgetEdit({&parentObjID, 1}, "Edit Rotation Duration",
                                     ImGui::GetItemID());
                     point.m_rotationDuration = time::seconds(std::max(0.0f, rotSeconds));
                     parent_.UpdateAnimationData(parentObjID);
                     FinishWidgetEditIfDiscrete();
                  }
                  if (ImGui::IsItemDeactivatedAfterEdit())
                  {
                     FlushPendingUIEdits();
                  }
               });
            }
         };

         if (startAnimationPointSelected_)
         {
            BlankLine();
            ImGui::SetNextItemOpen(true);
            if (ImGui::CollapsingHeader("Selected point"))
            {
               auto& startNode = animatable.GetStartAnimationPoint();

               if (ImGui::BeginTable("SelectedAnimationPointTable", 2))
               {
                  CreateRow("Idx", "0 (Start)");
                  ImGui::EndTable();
               }

               DrawWidget("Position", [this, &animatable, &enemyGameObject] {
                  auto startPos = animatable.GetAnimationStartLocation();
                  if (ImGui::DragFloat2("##StartPointPos", &startPos.x, 1.0f))
                  {
                     parent_.ResetObjectAnimation(currentlySelectedGameObject_);
                     BeginWidgetEdit({&currentlySelectedGameObject_, 1}, "Move Start Point",
                                     ImGui::GetItemID());
                     const auto moveDelta = startPos - enemyGameObject.GetPosition();
                     if (glm::length(moveDelta) > 0.0f)
                     {
                        enemyGameObject.Move(moveDelta);
                     }
                     parent_.UpdateAnimationData(currentlySelectedGameObject_, true);
                     FinishWidgetEditIfDiscrete();
                  }
                  if (ImGui::IsItemDeactivatedAfterEdit())
                  {
                     FlushPendingUIEdits();
                  }
               });

               renderPauseAndRotationControls(startNode, currentlySelectedGameObject_,
                                              Object::INVALID_ID);
            }
         }
         else if (Object::GetTypeFromID(selectedID) == ObjectType::ANIMATION_POINT)
         {
            BlankLine();
            ImGui::SetNextItemOpen(true);
            if (ImGui::CollapsingHeader("Selected point"))
            {
               auto& node =
                  dynamic_cast< AnimationPoint& >(parent_.GetLevel().GetObjectRef(selectedID));

               if (ImGui::BeginTable("SelectedAnimationPointTable", 2))
               {
                  const auto it =
                     stl::find_if(animationPoints, [selectedID](const auto& animationPoint) {
                        return animationPoint.GetID() == selectedID;
                     });
                  const auto idx = std::distance(animationPoints.begin(), it) + 1;

                  CreateRow("Idx", fmt::format("{}", idx));
                  ImGui::EndTable();
               }

               DrawWidget("Position", [this, &node, selectedID] {
                  auto pos = node.m_end;
                  if (ImGui::DragFloat2("##WaypointPos", &pos.x, 1.0f))
                  {
                     BeginWidgetEdit({&node.m_parent, 1}, "Move Animation Point",
                                     ImGui::GetItemID());
                     const auto delta = pos - node.m_end;
                     if (glm::length(delta) > 0.0f)
                     {
                        parent_.GetEditorObjectRefByLinkedID(selectedID).Move(delta);
                     }
                     FinishWidgetEditIfDiscrete();
                  }
                  if (ImGui::IsItemDeactivatedAfterEdit())
                  {
                     FlushPendingUIEdits();
                  }
               });

               DrawWidget("Move (s)", [this, &node] {
                  auto seconds = node.m_timeDuration.count();
                  if (ImGui::DragFloat("##MoveDuration", &seconds, 0.1f, 0.0f, 60.0f, "%.2f s"))
                  {
                     BeginWidgetEdit({&node.m_parent, 1}, "Edit Move Duration", ImGui::GetItemID());
                     node.m_timeDuration = time::seconds(std::max(0.0f, seconds));
                     parent_.UpdateAnimationData(node.m_parent);
                     FinishWidgetEditIfDiscrete();
                  }
                  if (ImGui::IsItemDeactivatedAfterEdit())
                  {
                     FlushPendingUIEdits();
                  }
               });

               renderPauseAndRotationControls(node, node.m_parent, selectedID);
            }
         }
      }
   }
}

void
EditorGUI::RenderSpriteAnimationControls(GameObject& gameObject)
{
   BlankLine();

   if (gameObject.HasSpriteAnimation())
   {
      ImGui::SetNextItemOpen(true, ImGuiCond_FirstUseEver);
   }

   if (!ImGui::CollapsingHeader("Sprite Animation"))
   {
      return;
   }

   const auto objID = gameObject.GetID();
   auto config = gameObject.GetSpriteAnimationConfig();
   const auto& availableSheets = SpriteAnimationLibrary::DiscoverAvailableSheets();

   bool enabled = config.enabled;
   if (ImGui::Checkbox("Enable sprite animation", &enabled))
   {
      const auto before = CaptureObjectSnapshot(objID);
      config.enabled = enabled;
      if (enabled && (config.sheetPath.empty() || config.character.empty()))
      {
         if (const auto* detected =
                SpriteAnimationLibrary::FindAnimationSetForTexture(gameObject.GetBaseTextureName());
             detected != nullptr)
         {
            config.sheetPath = detected->sheetPath;
            config.character = detected->characterName;
            config.clip = detected->GetDefaultClipName();
         }
         else if (!availableSheets.empty())
         {
            config.sheetPath = availableSheets.front();
            const auto chars = SpriteAnimationLibrary::GetCharactersInSheet(config.sheetPath);
            if (!chars.empty())
            {
               config.character = chars.front();
               if (const auto* set =
                      SpriteAnimationLibrary::GetAnimationSet(config.sheetPath, config.character);
                   set != nullptr)
               {
                  config.clip = set->GetDefaultClipName();
               }
            }
         }
      }
      gameObject.SetSpriteAnimation(config);
      config = gameObject.GetSpriteAnimationConfig();
      RecordObjectEdit({before}, {&objID, 1}, "Toggle Sprite Animation");
   }

   if (!config.enabled)
   {
      if (const auto* detected =
             SpriteAnimationLibrary::FindAnimationSetForTexture(gameObject.GetBaseTextureName());
          detected != nullptr)
      {
         const auto btnLabel =
            fmt::format("Auto-detect ({})##AutoDetectSpriteAnim", detected->characterName);
         if (ImGui::Button(btnLabel.c_str()))
         {
            const auto before = CaptureObjectSnapshot(objID);
            config.enabled = true;
            config.sheetPath = detected->sheetPath;
            config.character = detected->characterName;
            config.clip = detected->GetDefaultClipName();
            config.playing = true;
            gameObject.SetSpriteAnimation(config);
            RecordObjectEdit({before}, {&objID, 1}, "Enable Sprite Animation");
         }
      }
      return;
   }

   if (ImGui::BeginTable("SpriteAnimationTable", 2))
   {
      CreateActionRowLabel("Sheet", [&] {
         FillWidth();
         const char* preview = config.sheetPath.empty() ? "<None>" : config.sheetPath.c_str();
         if (ImGui::BeginCombo("##SpriteAnimSheet", preview))
         {
            for (const auto& sheet : availableSheets)
            {
               if (ImGui::Selectable(sheet.c_str(), sheet == config.sheetPath))
               {
                  const auto before = CaptureObjectSnapshot(objID);
                  config.sheetPath = sheet;
                  const auto chars = SpriteAnimationLibrary::GetCharactersInSheet(config.sheetPath);
                  config.character = chars.empty() ? std::string{} : chars.front();
                  config.clip.clear();
                  gameObject.SetSpriteAnimation(config);
                  config = gameObject.GetSpriteAnimationConfig();
                  RecordObjectEdit({before}, {&objID, 1}, "Change Sprite Sheet");
               }
            }
            ImGui::EndCombo();
         }
      });

      const auto characters = SpriteAnimationLibrary::GetCharactersInSheet(config.sheetPath);
      CreateActionRowLabel("Character", [&] {
         FillWidth();
         const char* preview = config.character.empty() ? "<None>" : config.character.c_str();
         if (ImGui::BeginCombo("##SpriteAnimCharacter", preview))
         {
            for (const auto& character : characters)
            {
               if (ImGui::Selectable(character.c_str(), character == config.character))
               {
                  const auto before = CaptureObjectSnapshot(objID);
                  config.character = character;
                  config.clip.clear();
                  gameObject.SetSpriteAnimation(config);
                  config = gameObject.GetSpriteAnimationConfig();
                  RecordObjectEdit({before}, {&objID, 1}, "Change Sprite Character");
               }
            }
            ImGui::EndCombo();
         }
      });

      if (gameObject.HasSpriteAnimation())
      {
         auto& animator = gameObject.GetSpriteAnimator();
         const auto* animSet = animator.GetAnimationSet();
         const auto* currentClip = animator.GetCurrentClip();

         CreateActionRowLabel("Clip", [&] {
            FillWidth();
            const char* preview = currentClip != nullptr ? currentClip->name.c_str() : "<None>";
            if (ImGui::BeginCombo("##SpriteAnimClip", preview))
            {
               for (const auto& clip : animSet->clips)
               {
                  const auto label =
                     fmt::format("{} ({}f, {:.0f} fps)", clip.name, clip.frameCount, clip.fps);
                  const bool selected = currentClip != nullptr && currentClip->name == clip.name;
                  if (ImGui::Selectable(label.c_str(), selected))
                  {
                     const auto before = CaptureObjectSnapshot(objID);
                     animator.SetDefaultClip(clip.name);
                     gameObject.ApplySpriteAnimationFrame();
                     RecordObjectEdit({before}, {&objID, 1}, "Change Sprite Clip");
                  }
               }
               ImGui::EndCombo();
            }
         });

         CreateActionRowLabel("Speed", [&] {
            FillWidth();
            float speed = animator.GetConfig().speed;
            if (ImGui::SliderFloat("##SpriteAnimSpeed", &speed, 0.0f, 3.0f, "%.2fx"))
            {
               BeginWidgetEdit({&objID, 1}, "Edit Sprite Speed", ImGui::GetItemID());
               animator.SetSpeed(speed);
               FinishWidgetEditIfDiscrete();
            }
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
               FlushPendingUIEdits();
            }
         });

         CreateActionRowLabel("Auto-play", [&] {
            bool defaultPlaying = animator.GetConfig().playing;
            if (ImGui::Checkbox("##SpriteAnimAutoPlay", &defaultPlaying))
            {
               const auto before = CaptureObjectSnapshot(objID);
               animator.SetDefaultPlaying(defaultPlaying);
               RecordObjectEdit({before}, {&objID, 1}, "Toggle Sprite Auto-play");
            }
         });
      }

      ImGui::EndTable();
   }

   if (gameObject.HasSpriteAnimation())
   {
      auto& animator = gameObject.GetSpriteAnimator();
      const auto* currentClip = animator.GetCurrentClip();
      const auto* animSet = animator.GetAnimationSet();

      const bool isPlaying = animator.IsPlaying();
      if (ImGui::Button(isPlaying ? "Pause##SpriteAnimPlay" : "Play##SpriteAnimPlay"))
      {
         animator.SetPlaying(!isPlaying);
      }
      ImGui::SameLine();
      if (ImGui::Button("Restart##SpriteAnimRestart"))
      {
         animator.RestartClip();
         gameObject.ApplySpriteAnimationFrame();
      }

      if (currentClip != nullptr && currentClip->frameCount > 0U)
      {
         auto frameIdx = static_cast< int32_t >(animator.GetCurrentFrameInClip());
         const auto maxFrame = static_cast< int32_t >(currentClip->frameCount - 1U);
         if (ImGui::SliderInt("Frame##SpriteAnimFrame", &frameIdx, 0, maxFrame))
         {
            animator.SetFrameInClip(static_cast< uint32_t >(frameIdx));
            gameObject.ApplySpriteAnimationFrame();
         }

         const auto info = fmt::format("{}x{} atlas | {:.0f} fps | {} | scale {:.2f}x",
                                       animSet->columns, animSet->rows, currentClip->fps,
                                       currentClip->loop ? "loop" : "one-shot",
                                       animSet->sizeMultiplier);
         ImGui::TextDisabled("%s", info.c_str());
      }
   }
}

void
EditorGUI::RenderCombatControls(GameObject& gameObject)
{
   BlankLine();
   ImGui::SetNextItemOpen(true);
   if (!ImGui::CollapsingHeader("Combat"))
   {
      return;
   }

   const auto objID = gameObject.GetID();
   if (gameObject.GetType() == ObjectType::ENEMY)
   {
      auto& enemy = dynamic_cast< Enemy& >(gameObject);
      const auto currentWeapon = enemy.GetWeaponType();
      const auto currentLabel = WeaponTypeToName(currentWeapon);

      if (ImGui::BeginTable("EnemyCombatTable", 2))
      {
         const auto totalWidth = ImGui::GetContentRegionAvail().x;
         ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthStretch, 0.35f * totalWidth);
         ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.65f * totalWidth);

         CreateActionRowLabel("Weapon", [&] {
            FillWidth();
            if (ImGui::BeginCombo("##EnemyWeapon", currentLabel.c_str()))
            {
               static constexpr std::array< WeaponType, 3 > WEAPON_OPTIONS = {
                  WeaponType::NONE,
                  WeaponType::KESTREL,
                  WeaponType::MASTIFF,
               };
               for (const auto option : WEAPON_OPTIONS)
               {
                  const auto optionName = WeaponTypeToName(option);
                  const bool isSelected = (option == currentWeapon);
                  if (ImGui::Selectable(optionName.c_str(), isSelected))
                  {
                     const auto before = CaptureObjectSnapshot(objID);
                     enemy.EquipWeapon(option);
                     RecordObjectEdit({before}, {&objID, 1}, "Change Enemy Weapon");
                  }
                  if (isSelected)
                  {
                     ImGui::SetItemDefaultFocus();
                  }
               }
               ImGui::EndCombo();
            }
         });

         ImGui::EndTable();
      }

      const auto summary = FormatWeaponSummary(currentWeapon);
      ImGui::TextDisabled("%s", summary.c_str());

      if (currentWeapon != WeaponType::NONE)
      {
         const auto& animCfg = gameObject.GetSpriteAnimationConfig();
         if (animCfg.enabled && !animCfg.character.empty()
             && ResolveArmedAnimationCharacter(animCfg.character, currentWeapon).empty())
         {
            ImGui::TextColored({0.95f, 0.70f, 0.25f, 1.0f},
                               "Note: '%s' has no armed sprite set for %s",
                               animCfg.character.c_str(), currentLabel.c_str());
         }
      }
      return;
   }

   if (gameObject.GetType() == ObjectType::PLAYER)
   {
      auto& player = dynamic_cast< Player& >(gameObject);
      const auto currentWeapons = player.GetWeapons();
      const auto currentLabel = FormatPlayerLoadoutLabel(currentWeapons);

      if (ImGui::BeginTable("PlayerCombatTable", 2))
      {
         const auto totalWidth = ImGui::GetContentRegionAvail().x;
         ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthStretch, 0.35f * totalWidth);
         ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.65f * totalWidth);

         CreateActionRowLabel("Starting Weapon", [&] {
            FillWidth();
            if (ImGui::BeginCombo("##PlayerStartingWeapon", currentLabel.c_str()))
            {
               for (const auto& preset : GetPlayerLoadoutPresets())
               {
                  const bool isSelected = (preset.weapons == currentWeapons);
                  if (ImGui::Selectable(preset.label, isSelected))
                  {
                     const auto before = CaptureObjectSnapshot(objID);
                     player.ConfigureWeapons(preset.weapons);
                     RecordObjectEdit({before}, {&objID, 1}, "Change Player Starting Weapon");
                  }
                  if (isSelected)
                  {
                     ImGui::SetItemDefaultFocus();
                  }
               }
               ImGui::EndCombo();
            }
         });

         ImGui::EndTable();
      }

      const auto equippedType = player.GetCurrentWeaponType();
      if (equippedType == WeaponType::NONE)
      {
         ImGui::TextDisabled("Starts unarmed (can loot dropped enemy weapons)");
      }
      else
      {
         const auto summary = FormatWeaponSummary(equippedType);
         ImGui::TextDisabled("Starts with: %s", WeaponTypeToName(equippedType).c_str());
         ImGui::TextDisabled("%s", summary.c_str());
      }
   }
}

void
EditorGUI::RenderGameObjectMenu() // NOLINT
{
   ImGui::SetNextWindowPos({windowSize_.x - windowWidth_, 0});
   ImGui::SetNextWindowSize(ImVec2(windowWidth_, gameObjectWindowHeight_));
   ImGui::Begin("Game Object");

   RenderGameObjectContent();

   ImGui::End();
}

} // namespace looper
