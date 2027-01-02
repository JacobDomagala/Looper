#include "animatable.hpp"
#include "audio/audio_engine.hpp"
#include "editor.hpp"
#include "editor_gui.hpp"
#include "emitter.hpp"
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
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string>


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

std::vector< Object::ID >
CollectNonEmitters(const std::vector< Object::ID >& ids)
{
   std::vector< Object::ID > result;
   result.reserve(ids.size());
   std::ranges::copy_if(ids, std::back_inserter(result), [](Object::ID id) {
      return Object::GetTypeFromID(id) != ObjectType::EMITTER;
   });
   return result;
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
         parent_.GetCamera().SetCameraAtPosition(currentLevel_->GetEntityPosition(object));
         parent_.HandleGameObjectClicked(object, false, true);

         // Don't make the UI jump
         setScrollTo_ = {};
      }
   }

   ImGui::EndChild();

   if (currentlySelectedGameObject_ != Object::INVALID_ID)
   {
      if (Object::GetTypeFromID(currentlySelectedGameObject_) == ObjectType::EMITTER)
      {
         RenderStandaloneEmitterContent();
      }
      else
      {
         RenderGameObjectContent();
      }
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

   const auto& allSelectedIDs = parent_.GetSelectedObjects();
   const auto gameObjectIDs = CollectNonEmitters(allSelectedIDs);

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

      if (!gameObjectIDs.empty())
      {
         CreateActionRowLabel(
            "RenderLayer",
            [this] {
               const auto items = std::to_array< std::string >(
                  {"1", "2", "3", "4", "5", "6", "7", "8", "9", "10"});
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
                        parent_.AddToWorkQueue([item, this] {
                           const auto newLayer = std::stoi(item);
                           const auto targets = CollectNonEmitters(parent_.GetSelectedObjects());
                           auto before = CaptureObjects(targets);
                           for (auto const object : targets)
                           {
                              parent_.GetLevel()
                                 .GetGameObjectRef(object)
                                 .GetSprite()
                                 .ChangeRenderLayer(newLayer);
                           }

                           for (auto& obj : selectedObjects_)
                           {
                              if (!obj.isEmitter)
                              {
                                 obj.layer = newLayer;
                              }
                           }

                           commonRenderLayer_ = {true, newLayer};
                           RecordObjectEdit(std::move(before), targets, "Change Render Layer");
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
                     const auto targets = CollectNonEmitters(parent_.GetSelectedObjects());
                     auto before = CaptureObjects(targets);
                     for (auto const object : targets)
                     {
                        parent_.GetLevel().GetGameObjectRef(object).SetHasCollision(
                           commonCollision_.second);
                     }

                     for (auto& object : selectedObjects_)
                     {
                        if (!object.isEmitter)
                        {
                           object.collision = commonCollision_.second;
                        }
                     }
                     commonCollision_.first = true;

                     parent_.GetLevel().UpdateCollisionTexture();
                     RecordObjectEdit(std::move(before), targets, "Toggle Collision");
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

         CreateActionRowLabel(
            "Blocks FOV",
            [this] {
               FillWidth();
               if (ImGui::Checkbox("##GroupBlocksFov", &commonBlocksFov_.second))
               {
                  parent_.AddToWorkQueue([this] {
                     const auto targets = CollectNonEmitters(parent_.GetSelectedObjects());
                     auto before = CaptureObjects(targets);
                     for (auto const object : targets)
                     {
                        parent_.GetLevel().GetGameObjectRef(object).SetBlocksFov(
                           commonBlocksFov_.second);
                     }

                     for (auto& object : selectedObjects_)
                     {
                        if (!object.isEmitter)
                        {
                           object.blocksFov = commonBlocksFov_.second;
                        }
                     }
                     commonBlocksFov_.first = true;

                     RecordObjectEdit(std::move(before), targets, "Toggle Blocks FOV");
                  });
               }
            },
            [this] {
               if (not commonBlocksFov_.first)
               {
                  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1.0f, 0.5f, 0.0f, 1.0f});
                  ImGui::Button(ICON_FA_CIRCLE_EXCLAMATION "##BlocksFovNotCommon");
                  if (ImGui::IsItemHovered())
                  {
                     ImGui::SetTooltip("Not all selected Objects have the same Blocks FOV set!");
                  }
                  ImGui::PopStyleColor(1);
               }
            });
      }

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
                  for (const auto option : GetAllWeaponTypes())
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

   if (!gameObjectIDs.empty())
   {
      RenderLightingControls(gameObjectIDs);
   }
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

   if (objectIDs.size() == 1U)
   {
      ImGui::Separator();
      if (ImGui::Button("Convert to Attached Light Emitter##ConvertLegacyLight"))
      {
         const auto objID = objectIDs.front();
         auto& gameObj = currentLevel_->GetGameObjectRef(objID);
         const auto before = CaptureObjectSnapshot(objID);
         auto mat = gameObj.GetSprite().GetLightingMaterial();

         EmitterSpec spec = MakeDefaultAttachedLightSpec();
         spec.name = gameObj.GetName() + " Light";
         spec.size = gameObj.GetSprite().GetSize();
         spec.localRotationDeg = mat.coneDirection;
         spec.light = LightEmitterParams::FromLightingMaterial(mat);
         gameObj.AddEmitter(spec);

         mat.emissionStrength = 0.0f;
         mat.hideSprite = false;
         gameObj.GetSprite().SetLightingMaterial(mat);

         RecordObjectEdit({before}, {&objID, 1}, "Convert to Attached Light Emitter");
      }
   }
}

void
EditorGUI::RenderLightEmitterParamsControls(
   const char* idPrefix, std::span< const Object::ID > editTargets,
   const LightEmitterParams& initialParams,
   const std::function< void(const LightEmitterParams&) >& applyFn)
{
   ImGui::PushID(idPrefix);

   auto params = initialParams;
   const auto editField = [&](const char* editLabel, auto widget) {
      const bool changed = widget();
      if (changed)
      {
         BeginWidgetEdit(editTargets, editLabel, ImGui::GetItemID());
         applyFn(SanitizeLightEmitterParams(params));
         FinishWidgetEditIfDiscrete();
      }
      if (ImGui::IsItemDeactivatedAfterEdit())
      {
         FlushPendingUIEdits();
      }
   };

   editField("Edit Emitter Color",
             [&] { return ImGui::ColorEdit3("Color", &params.color.x); });
   editField("Edit Emitter Strength", [&] {
      return ImGui::DragFloat("Strength", &params.strength, 0.1f, 0.0f, 100.0f, "%.2f",
                              ImGuiSliderFlags_AlwaysClamp);
   });

   if (params.strength <= 0.0f)
   {
      ImGui::PopID();
      return;
   }

   ImGui::Separator();

   editField("Edit Emitter Mode", [&] {
      constexpr std::array< renderer::LightEmitterMode, 4 > kModes = {
         renderer::LightEmitterMode::Static,
         renderer::LightEmitterMode::Blink,
         renderer::LightEmitterMode::Pulse,
         renderer::LightEmitterMode::Flicker,
      };
      bool changed = false;
      const auto preview = std::string(renderer::LightEmitterModeToString(params.emitterMode));
      if (ImGui::BeginCombo("Emitter mode", preview.c_str()))
      {
         for (const auto mode : kModes)
         {
            const bool isSelected = (params.emitterMode == mode);
            const auto itemLabel = std::string(renderer::LightEmitterModeToString(mode));
            if (ImGui::Selectable(itemLabel.c_str(), isSelected))
            {
               params.emitterMode = mode;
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

   const bool isBlink = params.emitterMode == renderer::LightEmitterMode::Blink;
   const bool isWave = params.emitterMode == renderer::LightEmitterMode::Pulse
                       || params.emitterMode == renderer::LightEmitterMode::Flicker;
   const bool isDynamicMode = isBlink || isWave;

   if (isBlink)
   {
      editField("Edit On Duration", [&] {
         return ImGui::DragFloat("On duration (s)", &params.onDuration, 0.1f, 0.0f, 60.0f,
                                 "%.2f s", ImGuiSliderFlags_AlwaysClamp);
      });
      editField("Edit Off Duration", [&] {
         return ImGui::DragFloat("Off duration (s)", &params.offDuration, 0.1f, 0.0f, 60.0f,
                                 "%.2f s", ImGuiSliderFlags_AlwaysClamp);
      });
      editField("Edit Fade Duration", [&] {
         return ImGui::DragFloat("Fade duration (s)", &params.fadeDuration, 0.05f, 0.0f, 10.0f,
                                 "%.2f s", ImGuiSliderFlags_AlwaysClamp);
      });
   }
   if (isWave)
   {
      editField("Edit Pulse Speed", [&] {
         return ImGui::DragFloat("Speed (Hz)", &params.pulseSpeed, 0.05f, 0.05f, 20.0f, "%.2f Hz",
                                 ImGuiSliderFlags_AlwaysClamp);
      });
   }
   if (isDynamicMode)
   {
      editField("Edit Min Intensity", [&] {
         return ImGui::SliderFloat("Min intensity", &params.minIntensity, 0.0f, 1.0f, "%.2f");
      });
      editField("Edit Phase Offset", [&] {
         return ImGui::DragFloat("Phase offset (s)", &params.phaseOffset, 0.1f, -60.0f, 60.0f,
                                 "%.2f s", ImGuiSliderFlags_AlwaysClamp);
      });
   }

   ImGui::Separator();

   editField("Edit Cone Angle", [&] {
      return ImGui::SliderFloat("Cone angle", &params.coneAngle, 1.0f, 360.0f, "%.0f deg");
   });

   if (params.HasCone())
   {
      editField("Edit Cone Softness", [&] {
         return ImGui::SliderFloat("Cone softness", &params.coneSoftness, 0.0f, 1.0f, "%.2f");
      });
      editField("Edit Light Rotation", [&] {
         constexpr std::array< renderer::LightRotationMode, 3 > kRotModes = {
            renderer::LightRotationMode::None,
            renderer::LightRotationMode::Spin,
            renderer::LightRotationMode::Sweep,
         };
         bool changed = false;
         const auto preview =
            std::string(renderer::LightRotationModeToString(params.rotationMode));
         if (ImGui::BeginCombo("Light rotation", preview.c_str()))
         {
            for (const auto mode : kRotModes)
            {
               const bool isSelected = (params.rotationMode == mode);
               const auto itemLabel = std::string(renderer::LightRotationModeToString(mode));
               if (ImGui::Selectable(itemLabel.c_str(), isSelected))
               {
                  params.rotationMode = mode;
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

      const bool isSpin = params.rotationMode == renderer::LightRotationMode::Spin;
      const bool isSweep = params.rotationMode == renderer::LightRotationMode::Sweep;
      if (isSpin || isSweep)
      {
         editField("Edit Rotation Speed", [&] {
            return ImGui::DragFloat("Rotation speed", &params.rotationSpeed, 1.0f, -720.0f, 720.0f,
                                    "%.1f deg/s", ImGuiSliderFlags_AlwaysClamp);
         });
      }
      if (isSweep)
      {
         editField("Edit Sweep Angle", [&] {
            return ImGui::SliderFloat("Sweep angle", &params.sweepAngle, 1.0f, 180.0f,
                                      "+/- %.0f deg");
         });
      }
      if ((isSpin || isSweep) && !isDynamicMode)
      {
         editField("Edit Phase Offset", [&] {
            return ImGui::DragFloat("Phase offset (s)", &params.phaseOffset, 0.1f, -60.0f, 60.0f,
                                    "%.2f s", ImGuiSliderFlags_AlwaysClamp);
         });
      }
   }

   ImGui::Separator();

   editField("Toggle Mounted Light",
             [&] { return ImGui::Checkbox("Mounted (ignore host)", &params.ignoreHostOccluder); });
   editField("Edit Light Elevation", [&] {
      return ImGui::SliderFloat("Light elevation", &params.lightElevation, 0.0f, 1.0f, "%.2f");
   });

   if (params.UsesDirectLightPass())
   {
      editField("Edit Light Radius", [&] {
         return ImGui::DragFloat("Light radius", &params.lightRadius, 5.0f, 10.0f, 4000.0f,
                                 "%.0f px", ImGuiSliderFlags_AlwaysClamp);
      });
   }

   ImGui::PopID();
}

void
EditorGUI::RenderSoundEmitterParamsControls(
   const char* idPrefix, std::span< const Object::ID > editTargets,
   const SoundEmitterParams& initialParams, bool showTrigger, const glm::vec2& previewWorldPos,
   const std::function< void(const SoundEmitterParams&) >& applyFn)
{
   ImGui::PushID(idPrefix);

   auto params = initialParams;
   const auto editField = [&](const char* editLabel, auto widget) {
      const bool changed = widget();
      if (changed)
      {
         BeginWidgetEdit(editTargets, editLabel, ImGui::GetItemID());
         applyFn(SanitizeSoundEmitterParams(params));
         FinishWidgetEditIfDiscrete();
      }
      if (ImGui::IsItemDeactivatedAfterEdit())
      {
         FlushPendingUIEdits();
      }
   };

   // Clip selector from discovered audio files + browse button
   const auto& availableClips = audio::DiscoverAvailableAudioClips();
   editField("Select Audio Clip", [&] {
      bool changed = false;
      const char* preview = params.clipPath.empty() ? "<None>" : params.clipPath.c_str();
      if (ImGui::BeginCombo("Audio clip", preview))
      {
         if (ImGui::Selectable("<None>", params.clipPath.empty()))
         {
            params.clipPath.clear();
            changed = true;
         }
         for (const auto& clip : availableClips)
         {
            const bool selected = (params.clipPath == clip);
            if (ImGui::Selectable(clip.c_str(), selected))
            {
               params.clipPath = clip;
               changed = true;
            }
            if (selected)
            {
               ImGui::SetItemDefaultFocus();
            }
         }
         ImGui::EndCombo();
      }
      return changed;
   });

   if (ImGui::Button("Browse...##BrowseAudioClip"))
   {
      auto targetsVec = std::vector< Object::ID >(editTargets.begin(), editTargets.end());
      parent_.AddToWorkQueue([this, targetsVec, applyFn, params]() mutable {
         const auto chosen = FileManager::FileDialog(
            AUDIO_DIR,
            {{"WAV audio", "wav"}, {"MP3 audio", "mp3"}, {"FLAC audio", "flac"}, {"OGG audio", "ogg"}},
            false);
         ImGui::GetIO().ClearEventsQueue();
         ImGui::GetIO().ClearInputKeys();
         parent_.GetWindow().MakeFocus();
         if (!chosen.empty() && currentLevel_)
         {
            const auto before = CaptureObjects(targetsVec);
            std::error_code ec;
            const auto rel = std::filesystem::relative(chosen, AUDIO_DIR, ec);
            params.clipPath = (!ec && !rel.empty() && !rel.generic_string().starts_with(".."))
                                 ? rel.generic_string()
                                 : chosen;
            applyFn(SanitizeSoundEmitterParams(params));
            (void)audio::DiscoverAvailableAudioClips(true);
            RecordObjectEdit(before, targetsVec, "Change Audio Clip");
         }
      });
   }

   ImGui::SameLine();
   ImGui::BeginDisabled(params.clipPath.empty());
   if (ImGui::Button(ICON_FA_PLAY " Test##TestSound"))
   {
      auto previewParams = params.ToOneShotParams();
      previewParams.spatial = false;
      audio::AudioEngine::PlayOneShot(params.clipPath, previewWorldPos, previewParams);
   }
   ImGui::EndDisabled();

   ImGui::SameLine();
   if (ImGui::Button("Stop##StopSound"))
   {
      audio::AudioEngine::StopAllOneShots();
      if (currentLevel_)
      {
         currentLevel_->StopAudio();
      }
   }

   ImGui::Separator();

   editField("Edit Sound Bus", [&] {
      constexpr std::array< audio::AudioBus, 3 > kBuses = {
         audio::AudioBus::SFX,
         audio::AudioBus::Music,
         audio::AudioBus::Ambient,
      };
      bool changed = false;
      const auto preview = std::string(audio::AudioBusToString(params.bus));
      if (ImGui::BeginCombo("Bus", preview.c_str()))
      {
         for (const auto bus : kBuses)
         {
            const bool selected = (params.bus == bus);
            const auto label = std::string(audio::AudioBusToString(bus));
            if (ImGui::Selectable(label.c_str(), selected))
            {
               params.bus = bus;
               changed = true;
            }
            if (selected)
            {
               ImGui::SetItemDefaultFocus();
            }
         }
         ImGui::EndCombo();
      }
      return changed;
   });

   if (showTrigger)
   {
      editField("Edit Sound Trigger", [&] {
         constexpr std::array< SoundTrigger, 6 > kTriggers = {
            SoundTrigger::Continuous,
            SoundTrigger::OnShot,
            SoundTrigger::OnReload,
            SoundTrigger::OnHit,
            SoundTrigger::OnDeath,
            SoundTrigger::Manual,
         };
         bool changed = false;
         const auto preview = std::string(SoundTriggerToString(params.trigger));
         if (ImGui::BeginCombo("Trigger", preview.c_str()))
         {
            for (const auto trigger : kTriggers)
            {
               const bool selected = (params.trigger == trigger);
               const auto label = std::string(SoundTriggerToString(trigger));
               if (ImGui::Selectable(label.c_str(), selected))
               {
                  params.trigger = trigger;
                  if (trigger != SoundTrigger::Continuous)
                  {
                     params.loop = false;
                     params.autoPlay = false;
                  }
                  changed = true;
               }
               if (selected)
               {
                  ImGui::SetItemDefaultFocus();
               }
            }
            ImGui::EndCombo();
         }
         return changed;
      });
   }

   if (params.trigger == SoundTrigger::Continuous)
   {
      editField("Toggle Loop", [&] { return ImGui::Checkbox("Loop", &params.loop); });
      editField("Toggle Auto-play", [&] { return ImGui::Checkbox("Auto-play", &params.autoPlay); });
   }

   editField("Toggle Spatial", [&] { return ImGui::Checkbox("Spatial (2D)", &params.spatial); });

   editField("Edit Volume", [&] {
      return ImGui::SliderFloat("Volume", &params.volume, 0.0f, 2.0f, "%.2f");
   });
   editField("Edit Pitch", [&] {
      return ImGui::SliderFloat("Pitch", &params.pitch, 0.25f, 4.0f, "%.2f");
   });
   editField("Edit Pitch Jitter", [&] {
      return ImGui::SliderFloat("Pitch jitter", &params.pitchJitter, 0.0f, 0.5f, "+/- %.2f");
   });

   if (params.spatial)
   {
      editField("Edit Min Distance", [&] {
         return ImGui::DragFloat("Min distance", &params.minDistance, 4.0f, 1.0f, 8000.0f,
                                 "%.0f px", ImGuiSliderFlags_AlwaysClamp);
      });
      editField("Edit Max Distance", [&] {
         return ImGui::DragFloat("Max distance", &params.maxDistance, 8.0f,
                                 params.minDistance + 1.0f, 16000.0f, "%.0f px",
                                 ImGuiSliderFlags_AlwaysClamp);
      });
      editField("Edit Rolloff", [&] {
         return ImGui::SliderFloat("Rolloff", &params.rolloff, 0.1f, 4.0f, "%.2f");
      });
   }

   if (params.trigger == SoundTrigger::Continuous)
   {
      editField("Edit Fade Time", [&] {
         return ImGui::DragFloat("Fade time (s)", &params.fadeTime, 0.05f, 0.0f, 15.0f, "%.2f s",
                                 ImGuiSliderFlags_AlwaysClamp);
      });
   }

   ImGui::PopID();
}

void
EditorGUI::RenderEmitterRegionControls(
   const char* idPrefix, std::span< const Object::ID > editTargets,
   const EmitterRegion& initialRegion,
   const std::function< void(const EmitterRegion&) >& applyFn)
{
   ImGui::PushID(idPrefix);

   auto region = initialRegion;
   const auto editField = [&](const char* editLabel, auto widget) {
      const bool changed = widget();
      if (changed)
      {
         BeginWidgetEdit(editTargets, editLabel, ImGui::GetItemID());
         applyFn(SanitizeEmitterRegion(region));
         FinishWidgetEditIfDiscrete();
      }
      if (ImGui::IsItemDeactivatedAfterEdit())
      {
         FlushPendingUIEdits();
      }
   };

   editField("Edit Region Shape", [&] {
      constexpr std::array< EmitterRegionShape, 3 > kShapes = {
         EmitterRegionShape::Point,
         EmitterRegionShape::Circle,
         EmitterRegionShape::Rectangle,
      };
      bool changed = false;
      const auto preview = std::string(EmitterRegionShapeToString(region.shape));
      if (ImGui::BeginCombo("Region shape", preview.c_str()))
      {
         for (const auto shape : kShapes)
         {
            const bool selected = (region.shape == shape);
            const auto label = std::string(EmitterRegionShapeToString(shape));
            if (ImGui::Selectable(label.c_str(), selected))
            {
               region.shape = shape;
               changed = true;
            }
            if (selected)
            {
               ImGui::SetItemDefaultFocus();
            }
         }
         ImGui::EndCombo();
      }
      return changed;
   });

   if (region.shape == EmitterRegionShape::Circle)
   {
      editField("Edit Region Radius", [&] {
         return ImGui::DragFloat("Radius", &region.radius, 4.0f, 1.0f, 16000.0f, "%.0f px",
                                 ImGuiSliderFlags_AlwaysClamp);
      });
   }
   else if (region.shape == EmitterRegionShape::Rectangle)
   {
      editField("Edit Region Half-Extents", [&] {
         return ImGui::DragFloat2("Half extents", &region.halfExtents.x, 4.0f, 1.0f, 16000.0f,
                                  "%.0f px", ImGuiSliderFlags_AlwaysClamp);
      });
   }

   if (region.IsRegional())
   {
      editField("Edit Region Falloff", [&] {
         return ImGui::DragFloat("Falloff", &region.falloff, 2.0f, 0.0f, 8000.0f, "%.0f px",
                                 ImGuiSliderFlags_AlwaysClamp);
      });
   }

   ImGui::PopID();
}

void
EditorGUI::RenderAttachedEmittersControls(GameObject& gameObject)
{
   BlankLine();
   if (gameObject.HasAttachedEmitters())
   {
      ImGui::SetNextItemOpen(true, ImGuiCond_FirstUseEver);
   }

   if (!ImGui::CollapsingHeader("Emitters"))
   {
      return;
   }

   const auto objID = gameObject.GetID();
   if (ImGui::Button("+ Add Light##AddAttachedLight"))
   {
      const auto before = CaptureObjectSnapshot(objID);
      auto spec = MakeDefaultAttachedLightSpec();
      spec.name = fmt::format("Light {}", gameObject.GetAttachedEmitters().size() + 1U);
      gameObject.AddEmitter(spec);
      RecordObjectEdit({before}, {&objID, 1}, "Add Attached Light Emitter");
   }
   ImGui::SameLine();
   if (ImGui::Button("+ Add Sound##AddAttachedSound"))
   {
      const auto before = CaptureObjectSnapshot(objID);
      auto spec = MakeDefaultAttachedSoundSpec();
      spec.name = fmt::format("Sound {}", gameObject.GetAttachedEmitters().size() + 1U);
      gameObject.AddEmitter(spec);
      RecordObjectEdit({before}, {&objID, 1}, "Add Attached Sound Emitter");
   }

   if (!gameObject.HasAttachedEmitters())
   {
      ImGui::TextDisabled("No emitters attached.");
      return;
   }

   std::optional< size_t > removeIndex;
   std::optional< size_t > duplicateIndex;

   auto& emitters = gameObject.GetAttachedEmitters();
   for (size_t i = 0; i < emitters.size(); ++i)
   {
      ImGui::PushID(static_cast< int >(i));
      auto spec = emitters.at(i).GetSpec();

      const auto headerLabel = fmt::format("{} [{}]{}###AttachedEmitter{}", spec.name,
                                           EmitterKindToString(spec.kind),
                                           spec.enabled ? "" : " (off)", i);
      const bool open = ImGui::TreeNodeEx(headerLabel.c_str(), ImGuiTreeNodeFlags_Framed
                                                                  | ImGuiTreeNodeFlags_DefaultOpen);
      if (open)
      {
         bool enabled = spec.enabled;
         if (ImGui::Checkbox("Enabled", &enabled))
         {
            const auto before = CaptureObjectSnapshot(objID);
            spec.enabled = enabled;
            emitters.at(i).SetSpec(spec);
            RecordObjectEdit({before}, {&objID, 1}, "Toggle Attached Emitter");
         }

         ImGui::SameLine();
         if (ImGui::Button("Duplicate"))
         {
            duplicateIndex = i;
         }

         ImGui::SameLine();
         ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1.0f, 0.35f, 0.35f, 1.0f});
         if (ImGui::Button(ICON_FA_XMARK " Remove"))
         {
            removeIndex = i;
         }
         ImGui::PopStyleColor();

         std::string nameBuf = spec.name;
         constexpr size_t kMaxNameLen = 64U;
         nameBuf.resize(kMaxNameLen);
         if (ImGui::InputText("Name", nameBuf.data(), nameBuf.size()))
         {
            nameBuf.resize(std::char_traits< char >::length(nameBuf.c_str()));
            BeginWidgetEdit({&objID, 1}, "Rename Attached Emitter", ImGui::GetItemID());
            spec.name = nameBuf;
            emitters.at(i).SetSpec(spec);
            FinishWidgetEditIfDiscrete();
         }
         if (ImGui::IsItemDeactivatedAfterEdit())
         {
            FlushPendingUIEdits();
         }

         auto localOffset = spec.localOffset;
         if (ImGui::DragFloat2("Local offset", &localOffset.x, 1.0f, -2048.0f, 2048.0f, "%.1f"))
         {
            BeginWidgetEdit({&objID, 1}, "Move Attached Emitter", ImGui::GetItemID());
            spec.localOffset = localOffset;
            emitters.at(i).SetSpec(spec);
            FinishWidgetEditIfDiscrete();
         }
         if (ImGui::IsItemDeactivatedAfterEdit())
         {
            FlushPendingUIEdits();
         }

         float localRot = spec.localRotationDeg;
         if (ImGui::DragFloat("Local rotation", &localRot, 1.0f, -360.0f, 360.0f, "%.1f deg",
                              ImGuiSliderFlags_AlwaysClamp))
         {
            BeginWidgetEdit({&objID, 1}, "Rotate Attached Emitter", ImGui::GetItemID());
            spec.localRotationDeg = localRot;
            emitters.at(i).SetSpec(spec);
            FinishWidgetEditIfDiscrete();
         }
         if (ImGui::IsItemDeactivatedAfterEdit())
         {
            FlushPendingUIEdits();
         }

         auto size = spec.size;
         if (ImGui::DragFloat2("Size", &size.x, 1.0f, EmitterSpec::MIN_SIZE.x,
                               EmitterSpec::MAX_SIZE.x, "%.0f", ImGuiSliderFlags_AlwaysClamp))
         {
            BeginWidgetEdit({&objID, 1}, "Resize Attached Emitter", ImGui::GetItemID());
            spec.size = size;
            emitters.at(i).SetSpec(spec);
            FinishWidgetEditIfDiscrete();
         }
         if (ImGui::IsItemDeactivatedAfterEdit())
         {
            FlushPendingUIEdits();
         }

         if (spec.kind == EmitterKind::Light)
         {
            ImGui::Separator();
            RenderLightEmitterParamsControls("LightParams", {&objID, 1}, spec.light,
                                             [&emitters, i](const LightEmitterParams& updated) {
                                                auto nextSpec = emitters.at(i).GetSpec();
                                                nextSpec.light = updated;
                                                emitters.at(i).SetSpec(nextSpec);
                                             });
         }
         else if (spec.kind == EmitterKind::Sound)
         {
            ImGui::Separator();
            const auto worldPos =
               emitters.at(i)
                  .ComputeWorldTransform(gameObject.GetPosition(), gameObject.GetWorldFacingAngle())
                  .position;
            RenderSoundEmitterParamsControls(
               "SoundParams", {&objID, 1}, spec.sound, true, worldPos,
               [this, objID, i](const SoundEmitterParams& updated) {
                  if (!currentLevel_ || !currentLevel_->HasObject(objID))
                  {
                     return;
                  }
                  auto& attached = currentLevel_->GetGameObjectRef(objID).GetAttachedEmitters();
                  if (i < attached.size())
                  {
                     auto nextSpec = attached.at(i).GetSpec();
                     nextSpec.sound = updated;
                     attached.at(i).SetSpec(nextSpec);
                  }
               });
         }

         ImGui::TreePop();
      }

      ImGui::PopID();
   }

   if (duplicateIndex.has_value())
   {
      const auto before = CaptureObjectSnapshot(objID);
      auto copySpec = gameObject.GetAttachedEmitters().at(*duplicateIndex).GetSpec();
      copySpec.name += " Copy";
      copySpec.localOffset += glm::vec2{12.0f, 0.0f};
      gameObject.AddEmitter(copySpec);
      RecordObjectEdit({before}, {&objID, 1}, "Duplicate Attached Emitter");
   }
   else if (removeIndex.has_value())
   {
      const auto before = CaptureObjectSnapshot(objID);
      gameObject.RemoveEmitter(*removeIndex);
      RecordObjectEdit({before}, {&objID, 1}, "Remove Attached Emitter");
   }
}

void
EditorGUI::RenderStandaloneEmitterContent()
{
   if (newGroupPushed_)
   {
      CreateNewGroup();
   }

   const auto emitterID = currentlySelectedGameObject_;
   auto& emitter = currentLevel_->GetEmitterRef(emitterID);

   ImGui::SetNextItemOpen(true);
   if (ImGui::CollapsingHeader("Selected"))
   {
      DrawWidget("Name", [this, &emitter, emitterID] {
         auto name = emitter.GetName();
         constexpr size_t kNameLength = 48U;
         name.resize(kNameLength);
         if (ImGui::InputText("##EmitterName", name.data(), name.size()))
         {
            name.resize(std::char_traits< char >::length(name.c_str()));
            BeginWidgetEdit({&emitterID, 1}, "Rename Emitter", ImGui::GetItemID());
            emitter.SetName(name);
            ObjectUpdated(emitterID);
            FinishWidgetEditIfDiscrete();
         }
         if (ImGui::IsItemDeactivatedAfterEdit())
         {
            FlushPendingUIEdits();
         }
      });

      if (ImGui::BeginTable("EmitterTable", 2))
      {
         CreateActionRowLabel("Group", [this, &emitter] {
            FillWidth();
            if (ImGui::BeginCombo("##EmitterGroup", emitter.editorGroup_.c_str()))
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

         CreateRow("Type", emitter.GetTypeString());
         CreateActionRowLabel("Kind", [this, &emitter, emitterID] {
            constexpr std::array< EmitterKind, 2 > kKinds = {
               EmitterKind::Light,
               EmitterKind::Sound,
            };
            FillWidth();
            const auto preview = std::string(EmitterKindToString(emitter.GetKind()));
            if (ImGui::BeginCombo("##EmitterKind", preview.c_str()))
            {
               for (const auto kind : kKinds)
               {
                  const bool selected = (emitter.GetKind() == kind);
                  const auto label = std::string(EmitterKindToString(kind));
                  if (ImGui::Selectable(label.c_str(), selected) && !selected)
                  {
                     const auto before = CaptureObjectSnapshot(emitterID);
                     emitter.ReleaseRenderResources();
                     emitter.ReleaseAudioResources();
                     emitter.SetKind(kind);
                     RecordObjectEdit({before}, {&emitterID, 1}, "Change Emitter Kind");
                  }
                  if (selected)
                  {
                     ImGui::SetItemDefaultFocus();
                  }
               }
               ImGui::EndCombo();
            }
         });
         CreateRow("ID", fmt::format("{}", emitterID));

         CreateActionRowLabel("Enabled", [this, &emitter, emitterID] {
            bool enabled = emitter.IsEnabled();
            if (ImGui::Checkbox("##EmitterEnabled", &enabled))
            {
               const auto before = CaptureObjectSnapshot(emitterID);
               emitter.SetEnabled(enabled);
               RecordObjectEdit({before}, {&emitterID, 1}, "Toggle Emitter");
            }
         });

         ImGui::EndTable();
      }
   }

   BlankLine();

   ImGui::SetNextItemOpen(true);
   if (ImGui::CollapsingHeader("Transform"))
   {
      DrawWidget("Position", [this, &emitter, emitterID] {
         auto pos = emitter.GetPosition();
         if (ImGui::DragFloat2("##EmitterPosition", &pos.x, 1.0f))
         {
            BeginWidgetEdit({&emitterID, 1}, "Move Emitter", ImGui::GetItemID());
            emitter.SetPosition(pos);
            ObjectUpdated(emitterID);
            if (onSyncGizmoAfterHistory_)
            {
               onSyncGizmoAfterHistory_();
            }
            FinishWidgetEditIfDiscrete();
         }
         if (ImGui::IsItemDeactivatedAfterEdit())
         {
            FlushPendingUIEdits();
         }
      });

      DrawWidget("Size", [this, &emitter, emitterID] {
         auto size = emitter.GetSize();
         if (ImGui::DragFloat2("##EmitterSize", &size.x, 1.0f, EmitterSpec::MIN_SIZE.x,
                               EmitterSpec::MAX_SIZE.x, "%.0f", ImGuiSliderFlags_AlwaysClamp))
         {
            BeginWidgetEdit({&emitterID, 1}, "Resize Emitter", ImGui::GetItemID());
            emitter.SetSize(size);
            FinishWidgetEditIfDiscrete();
         }
         if (ImGui::IsItemDeactivatedAfterEdit())
         {
            FlushPendingUIEdits();
         }
      });

      DrawWidget("Rotate", [this, &emitter, emitterID] {
         float rotationDeg = emitter.GetRotation(renderer::RotationType::degrees);
         if (ImGui::DragFloat("##EmitterRotate", &rotationDeg, 1.0f, -360.0f, 360.0f, "%.1f deg",
                              ImGuiSliderFlags_AlwaysClamp))
         {
            BeginWidgetEdit({&emitterID, 1}, "Rotate Emitter", ImGui::GetItemID());
            emitter.Rotate(rotationDeg, false, renderer::RotationType::degrees);
            if (onSyncGizmoAfterHistory_)
            {
               onSyncGizmoAfterHistory_();
            }
            FinishWidgetEditIfDiscrete();
         }
         if (ImGui::IsItemDeactivatedAfterEdit())
         {
            FlushPendingUIEdits();
         }
      });
   }

   BlankLine();

   if (emitter.GetKind() == EmitterKind::Light)
   {
      ImGui::SetNextItemOpen(true);
      if (ImGui::CollapsingHeader("Light Emitter"))
      {
         RenderLightEmitterParamsControls("StandaloneLight", {&emitterID, 1},
                                          emitter.GetLightParams(),
                                          [&emitter](const LightEmitterParams& updated) {
                                             emitter.SetLightParams(updated);
                                          });
      }
   }
   else if (emitter.GetKind() == EmitterKind::Sound)
   {
      ImGui::SetNextItemOpen(true);
      if (ImGui::CollapsingHeader("Region"))
      {
         RenderEmitterRegionControls("StandaloneRegion", {&emitterID, 1}, emitter.GetRegion(),
                                     [&emitter](const EmitterRegion& updated) {
                                        emitter.SetRegion(updated);
                                     });
      }

      BlankLine();
      ImGui::SetNextItemOpen(true);
      if (ImGui::CollapsingHeader("Sound Emitter"))
      {
         RenderSoundEmitterParamsControls("StandaloneSound", {&emitterID, 1},
                                          emitter.GetSoundParams(), true, emitter.GetPosition(),
                                          [this, emitterID](const SoundEmitterParams& updated) {
                                             if (currentLevel_ && currentLevel_->HasObject(emitterID))
                                             {
                                                currentLevel_->GetEmitterRef(emitterID)
                                                   .SetSoundParams(updated);
                                             }
                                          });
      }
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
         CreateActionRowLabel("Blocks FOV", [this, &gameObject] {
            auto blocksFov = gameObject.GetBlocksFov();
            if (ImGui::Checkbox("##Blocks FOV", &blocksFov))
            {
               const auto before = CaptureObjectSnapshot(currentlySelectedGameObject_);
               gameObject.SetBlocksFov(blocksFov);
               if (const auto obj = stl::find_if(selectedObjects_,
                                                 [curID = currentlySelectedGameObject_](
                                                    const auto& sel) { return sel.ID == curID; });
                   obj != selectedObjects_.end())
               {
                  obj->blocksFov = blocksFov;
               }
               RecalculateCommonProperties();
               RecordObjectEdit({before}, {&currentlySelectedGameObject_, 1}, "Toggle Blocks FOV");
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
      RenderAttachedEmittersControls(gameObject);
      RenderSpriteAnimationControls(gameObject);
      const auto objType = gameObject.GetType();
      if (objType == ObjectType::ENEMY || objType == ObjectType::PLAYER)
      {
         RenderInventoryControls(gameObject);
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
EditorGUI::RenderInventoryControls(GameObject& gameObject)
{
   BlankLine();
   ImGui::SetNextItemOpen(true);
   if (!ImGui::CollapsingHeader("Inventory"))
   {
      return;
   }

   const auto objID = gameObject.GetID();
   const auto allWeapons = GetAllWeaponTypes();

   if (gameObject.GetType() == ObjectType::ENEMY)
   {
      auto& enemy = dynamic_cast< Enemy& >(gameObject);
      const auto currentWeapon = enemy.GetWeaponType();
      const auto currentLabel = WeaponTypeToName(currentWeapon);

      if (ImGui::BeginTable("EnemyInventoryTable", 2))
      {
         const auto totalWidth = ImGui::GetContentRegionAvail().x;
         ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthStretch, 0.40f * totalWidth);
         ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.60f * totalWidth);

         CreateActionRowLabel("Weapon", [&] {
            FillWidth();
            if (ImGui::BeginCombo("##EnemyWeapon", currentLabel.c_str()))
            {
               for (const auto option : allWeapons)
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
      return;
   }

   if (gameObject.GetType() == ObjectType::PLAYER)
   {
      auto& player = dynamic_cast< Player& >(gameObject);

      if (ImGui::BeginTable("PlayerInventoryTable", 2))
      {
         const auto totalWidth = ImGui::GetContentRegionAvail().x;
         ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthStretch, 0.40f * totalWidth);
         ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.60f * totalWidth);

         for (size_t slot = 0; slot < PLAYER_RANGED_WEAPON_SLOTS; ++slot)
         {
            const auto currentWeapon = player.GetConfiguredRangedWeaponSlot(slot);
            const auto currentLabel = WeaponTypeToName(currentWeapon);
            const auto rowLabel = fmt::format("Ranged Slot {}", slot + 1U);
            const auto comboId = fmt::format("##PlayerRangedSlot{}", slot + 1U);

            CreateActionRowLabel(rowLabel, [&] {
               FillWidth();
               if (ImGui::BeginCombo(comboId.c_str(), currentLabel.c_str()))
               {
                  for (const auto option : allWeapons)
                  {
                     const auto optionName = WeaponTypeToName(option);
                     const bool isSelected = (option == currentWeapon);
                     if (ImGui::Selectable(optionName.c_str(), isSelected))
                     {
                        const auto before = CaptureObjectSnapshot(objID);
                        player.SetRangedWeaponSlot(slot, option);
                        RecordObjectEdit({before}, {&objID, 1}, "Change Inventory Weapon");
                     }
                     if (isSelected)
                     {
                        ImGui::SetItemDefaultFocus();
                     }
                  }
                  ImGui::EndCombo();
               }
            });
         }

         ImGui::EndTable();
      }
   }
}

void
EditorGUI::RenderGameObjectMenu() // NOLINT
{
   ImGui::SetNextWindowPos({windowSize_.x - windowWidth_, 0});
   ImGui::SetNextWindowSize(ImVec2(windowWidth_, gameObjectWindowHeight_));
   ImGui::Begin("Game Object");

   if (Object::GetTypeFromID(currentlySelectedGameObject_) == ObjectType::EMITTER)
   {
      RenderStandaloneEmitterContent();
   }
   else
   {
      RenderGameObjectContent();
   }

   ImGui::End();
}

} // namespace looper
