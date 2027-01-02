#include "game/emitter.hpp"
#include "game/emitter_json.hpp"
#include "game/level.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>

namespace {

void
Require(bool condition, const char* message)
{
   if (!condition)
   {
      throw std::runtime_error(message);
   }
}

bool
Near(float a, float b, float eps = 1e-3f)
{
   return std::abs(a - b) <= eps;
}

void
TestLightParamsAndMaterialConversion()
{
   auto params = looper::MakeDefaultAttachedLightSpec().light;
   Require(params.ignoreHostOccluder,
           "Attached light default should ignore host occluder to avoid self-shadowing");
   Require(params.UsesDirectLightPass(),
           "Attached light with ignoreHostOccluder must use direct light pass");
   Require(!params.HasCone() && !params.HasDynamicLight(),
           "Default attached light must be static omnidirectional");

   const auto matEnabled = params.ToLightingMaterial(true);
   Require(matEnabled.hideSprite && matEnabled.opacity == 0.0f && !matEnabled.receivesLight
              && Near(matEnabled.emissionStrength, params.strength),
           "ToLightingMaterial(true) must produce a hidden non-blocking emitting material");

   const auto matDisabled = params.ToLightingMaterial(false);
   Require(matDisabled.emissionStrength == 0.0f,
           "ToLightingMaterial(false) must zero emissionStrength");

   params.coneAngle = 55.0f;
   params.coneSoftness = 0.4f;
   params.rotationMode = looper::renderer::LightRotationMode::Sweep;
   params.rotationSpeed = 60.0f;
   params.sweepAngle = 35.0f;
   params.emitterMode = looper::renderer::LightEmitterMode::Pulse;
   params.pulseSpeed = 2.5f;
   params.minIntensity = 0.25f;
   Require(params.HasCone() && params.HasDynamicLight(),
           "Sweeping/pulsing cone light must report HasCone and HasDynamicLight");

   const auto roundTrip = looper::LightEmitterParams::FromLightingMaterial(
      params.ToLightingMaterial(true));
   Require(looper::LightEmitterParamsEqual(params, roundTrip),
           "LightEmitterParams must round-trip cleanly through LightingMaterial");

   // Sanitization of non-finite & out-of-range values
   looper::LightEmitterParams bad;
   bad.color = {std::numeric_limits< float >::quiet_NaN(), -5.0f, 3.0f};
   bad.strength = std::numeric_limits< float >::infinity();
   bad.coneAngle = 0.0f;
   bad.lightRadius = -100.0f;
   bad = looper::SanitizeLightEmitterParams(bad);
   Require(Near(bad.color.x, 1.0f) && Near(bad.color.y, 0.0f) && Near(bad.color.z, 1.0f)
              && Near(bad.strength, 6.0f) && Near(bad.coneAngle, 1.0f)
              && Near(bad.lightRadius, 10.0f),
           "SanitizeLightEmitterParams must clamp and replace non-finite inputs");
}

void
TestEmitterRegions()
{
   // Circle region with falloff
   looper::EmitterRegion circle;
   circle.shape = looper::EmitterRegionShape::Circle;
   circle.radius = 100.0f;
   circle.falloff = 50.0f;

   Require(circle.IsRegional(), "Circle region must report IsRegional");
   Require(circle.ContainsPoint({10.0f, 20.0f}, 0.0f, {60.0f, 20.0f}),
           "Point within circle radius must be contained");
   Require(!circle.ContainsPoint({10.0f, 20.0f}, 0.0f, {120.0f, 20.0f}),
           "Point outside circle radius must not be contained");
   Require(Near(circle.EvaluateWeight({0.0f, 0.0f}, 0.0f, {50.0f, 0.0f}), 1.0f),
           "Inside circle must have weight 1.0");
   Require(Near(circle.EvaluateWeight({0.0f, 0.0f}, 0.0f, {125.0f, 0.0f}), 0.5f),
           "Midpoint of circle falloff must evaluate to 0.5");
   Require(Near(circle.EvaluateWeight({0.0f, 0.0f}, 0.0f, {160.0f, 0.0f}), 0.0f),
           "Beyond circle radius + falloff must evaluate to 0.0");

   // Rotated rectangle region (90 degrees: X half-extent 200 becomes Y half-extent 200)
   looper::EmitterRegion rect;
   rect.shape = looper::EmitterRegionShape::Rectangle;
   rect.halfExtents = {200.0f, 50.0f};
   rect.falloff = 40.0f;

   const float rot90 = std::numbers::pi_v< float > * 0.5f;
   Require(rect.ContainsPoint({0.0f, 0.0f}, rot90, {0.0f, 180.0f}),
           "Point along rotated major axis must lie inside rectangle");
   Require(!rect.ContainsPoint({0.0f, 0.0f}, rot90, {100.0f, 0.0f}),
           "Point outside rotated minor axis must lie outside rectangle");
   const float midEdgeWeight = rect.EvaluateWeight({0.0f, 0.0f}, rot90, {70.0f, 0.0f});
   Require(Near(midEdgeWeight, 0.5f),
           "Point 20 units outside rotated rectangle with 40 falloff must evaluate to 0.5");
}

void
TestAttachedWorldTransformAndRewind()
{
   // Facing +Y (90 deg): local forward offset (30, 10) rotates to (-10, 30)
   const float facing90 = std::numbers::pi_v< float > * 0.5f;
   const auto world =
      looper::ComputeAttachedWorldTransform({100.0f, 200.0f}, facing90, {30.0f, 10.0f}, -15.0f);
   Require(Near(world.position.x, 90.0f) && Near(world.position.y, 230.0f),
           "Attached emitter local offset must rotate with host facing angle");
   Require(Near(world.rotationRad, facing90 + glm::radians(-15.0f)),
           "Attached emitter world rotation must sum host facing and local rotation");

   // Dynamic attached emitter updates and rewinds accurately
   auto spec = looper::MakeDefaultAttachedLightSpec();
   spec.light.emitterMode = looper::renderer::LightEmitterMode::Blink;
   looper::AttachedEmitter attached(spec);
   Require(attached.HasDynamicLight(), "Blink attached emitter must report HasDynamicLight");

   attached.Update(0.5f, false);
   attached.Update(0.5f, false);
   attached.Update(0.5f, false);
   Require(Near(attached.GetLightTime(), 1.5f), "Attached lightTime must advance during Update");

   attached.Update(0.0f, true);
   Require(Near(attached.GetLightTime(), 1.0f), "Rewind step 1 must restore lightTime to 1.0");
   attached.Update(0.0f, true);
   Require(Near(attached.GetLightTime(), 0.5f), "Rewind step 2 must restore lightTime to 0.5");

   // Headless Render() & ReleaseRenderResources() must be safe without Vulkan
   attached.Render({100.0f, 200.0f}, facing90, true);
   attached.Render({100.0f, 200.0f}, facing90, false);
   attached.ReleaseRenderResources();

   attached.UpdatePreview(0.75f);
   Require(Near(attached.GetLightTime(), 1.25f), "UpdatePreview must advance lightTime");
   attached.ResetDynamicLight();
   Require(Near(attached.GetLightTime(), 0.0f), "ResetDynamicLight must reset lightTime to 0");
}

void
TestStandaloneEmitterAndJson()
{
   Require(looper::Object::GetTypeFromString("Emitter") == looper::ObjectType::EMITTER,
           "Object::GetTypeFromString('Emitter') must resolve to ObjectType::EMITTER");

   auto spec = looper::MakeDefaultStandaloneLightSpec();
   spec.name = "Alley Beacon";
   spec.size = {48.0f, 16.0f};
   spec.region.shape = looper::EmitterRegionShape::Circle;
   spec.region.radius = 320.0f;
   spec.region.falloff = 80.0f;
   spec.light.color = {1.0f, 0.25f, 0.05f};
   spec.light.strength = 14.0f;
   spec.light.emitterMode = looper::renderer::LightEmitterMode::Flicker;
   spec.light.pulseSpeed = 1.8f;
   spec.light.minIntensity = 0.2f;
   spec.light.coneAngle = 70.0f;
   spec.light.coneSoftness = 0.3f;
   spec.light.rotationMode = looper::renderer::LightRotationMode::Spin;
   spec.light.rotationSpeed = 120.0f;
   spec.light.lightElevation = 0.5f;
   spec.light.lightRadius = 600.0f;
   spec.light.ignoreHostOccluder = true;

   looper::Emitter emitter({300.0f, 400.0f}, spec);
   emitter.Rotate(45.0f, false, looper::renderer::RotationType::degrees);
   emitter.editorGroup_ = "Alley Lights";

   Require(emitter.GetType() == looper::ObjectType::EMITTER,
           "Standalone Emitter must have ObjectType::EMITTER");
   Require(looper::Object::GetTypeFromID(emitter.GetID()) == looper::ObjectType::EMITTER,
           "Standalone Emitter ID must encode ObjectType::EMITTER");
   Require(emitter.GetTypeString() == "Emitter",
           "Standalone Emitter type string must be 'Emitter'");
   Require(emitter.ContainsPoint({300.0f, 400.0f}), "Emitter center must be pickable");
   Require(!emitter.ContainsPoint({500.0f, 400.0f}), "Distant point must not hit emitter");

   // Update & rewind standalone emitter position, rotation, and lightTime
   emitter.Update(0.25f, false);
   emitter.Move({50.0f, -25.0f});
   emitter.Update(0.25f, false);
   Require(Near(emitter.GetPosition().x, 350.0f) && Near(emitter.GetLightTime(), 0.5f),
           "Standalone emitter must track position and lightTime");
   emitter.Update(0.0f, true);
   Require(Near(emitter.GetPosition().x, 350.0f) && Near(emitter.GetLightTime(), 0.25f),
           "First rewind step must restore state before second update");
   emitter.Update(0.0f, true);
   Require(Near(emitter.GetPosition().x, 300.0f) && Near(emitter.GetLightTime(), 0.0f),
           "Second rewind step must restore original position and lightTime");

   // JSON round-trip for standalone emitter
   const auto json = looper::WriteStandaloneEmitter(emitter);
   Require(!json.contains("texture"), "Standalone emitter JSON must not require a texture field");
   const auto parsed = looper::ReadStandaloneEmitterData(json);
   Require(Near(parsed.position.x, 300.0f) && Near(parsed.position.y, 400.0f)
              && Near(parsed.rotationRad, glm::radians(45.0f))
              && parsed.editorGroup == "Alley Lights"
              && looper::EmitterSpecsEqual(parsed.spec, emitter.GetSpec()),
           "Standalone emitter must round-trip cleanly through JSON");

   // JSON round-trip for attached emitter spec
   auto attachedSpec = looper::MakeDefaultAttachedLightSpec();
   attachedSpec.name = "Flashlight";
   attachedSpec.localOffset = {26.0f, -4.0f};
   attachedSpec.localRotationDeg = 12.5f;
   attachedSpec.light.coneAngle = 50.0f;
   const auto attachedJson = looper::WriteEmitterSpec(attachedSpec, true);
   const auto attachedRestored =
      looper::ReadEmitterSpec(attachedJson, looper::MakeDefaultAttachedLightSpec());
   Require(looper::EmitterSpecsEqual(attachedSpec, attachedRestored),
           "Attached EmitterSpec must round-trip cleanly through JSON");
}

void
TestLevelEmitterManagement()
{
   looper::Level level;
   const auto id1 = level.AddEmitter({100.0f, 100.0f});
   auto spec2 = looper::MakeDefaultStandaloneLightSpec();
   spec2.name = "Beacon 2";
   spec2.light.emitterMode = looper::renderer::LightEmitterMode::Pulse;
   const auto id2 = level.AddEmitter({250.0f, 350.0f}, spec2);
   const auto id3 = level.AddGameObject(looper::ObjectType::EMITTER, {400.0f, 500.0f});

   Require(level.GetEmitters().size() == 3U, "Level must hold 3 standalone emitters");
   Require(level.HasObject(id1) && level.HasObject(id2) && level.HasObject(id3),
           "Level::HasObject must recognize all standalone emitter IDs");
   Require(&level.GetObjectRef(id2) == &level.GetEmitterRef(id2),
           "Level::GetObjectRef must resolve ObjectType::EMITTER");

   level.MoveEntity(id2, {10.0f, -20.0f});
   Require(Near(level.GetEntityPosition(id2).x, 260.0f)
              && Near(level.GetEntityPosition(id2).y, 330.0f),
           "Level::MoveEntity must move standalone emitters");

   level.SetEntityEditorGroup(id2, "Outdoor Lights");
   Require(level.GetEntityEditorGroup(id2) == "Outdoor Lights",
           "Level editor group helpers must work on standalone emitters");

   // Delete middle emitter and verify swap-pop keeps remaining index map intact
   level.DeleteObject(id1);
   Require(!level.HasObject(id1) && level.HasObject(id2) && level.HasObject(id3),
           "Deleting one emitter must keep remaining emitters accessible");
   Require(level.GetEmitterRef(id2).GetName() == "Beacon 2",
           "Remaining emitter lookup must stay valid after swap-pop delete");
   Require(Near(level.GetEntityPosition(id3).x, 400.0f),
           "Swapped emitter lookup must stay valid after swap-pop delete");

   // Re-adding with forcedID (used by Undo/Redo)
   const auto restoredId = level.AddEmitterWithID({100.0f, 100.0f}, id1);
   Require(restoredId == id1 && level.HasObject(id1),
           "AddEmitterWithID must restore deleted emitter under its original ID");

   // Dynamic light preview stepping & reset
   level.UpdateDynamicLights(looper::time::milliseconds(500.0f));
   Require(Near(level.GetEmitterRef(id2).GetLightTime(), 0.5f),
           "Level::UpdateDynamicLights must advance dynamic standalone emitters");
   level.ResetDynamicLights();
   Require(Near(level.GetEmitterRef(id2).GetLightTime(), 0.0f),
           "Level::ResetDynamicLights must reset standalone emitter lightTime");

   level.Quit();
   Require(level.GetEmitters().empty(), "Level::Quit must clear standalone emitters");
}

} // namespace

int
main()
try
{
   TestLightParamsAndMaterialConversion();
   TestEmitterRegions();
   TestAttachedWorldTransformAndRewind();
   TestStandaloneEmitterAndJson();
   TestLevelEmitterManagement();

   std::cout << "All emitter tests passed\n";
   return EXIT_SUCCESS;
}
catch (const std::exception& error)
{
   std::cerr << "emitter_tests failed: " << error.what() << '\n';
   return EXIT_FAILURE;
}
catch (...)
{
   std::cerr << "emitter_tests failed with unknown exception\n";
   return EXIT_FAILURE;
}
