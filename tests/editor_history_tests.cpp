#include "editor_history.hpp"
#include "path_animation_controller.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

int gFailures = 0;

void
Check(bool condition, const char* expr, int line)
{
   if (!condition)
   {
      std::cerr << "FAIL line " << line << ": " << expr << '\n';
      ++gFailures;
   }
}

#define CHECK(expr) Check((expr), #expr, __LINE__)

looper::ObjectSnapshot
MakeSnapshot(looper::Object::ID id, const std::string& name, glm::vec2 pos)
{
   looper::ObjectSnapshot snap;
   snap.id = id;
   snap.type = looper::ObjectType::OBJECT;
   snap.name = name;
   snap.position = pos;
   snap.size = {64.0f, 64.0f};
   snap.rotation = 0.0f;
   snap.baseTexture = "Default128.png";
   snap.renderLayer = 2;
   snap.hasCollision = false;
   snap.editorGroup = "Default";
   return snap;
}

void
TestBasicUndoRedo()
{
   looper::EditorHistory history;
   CHECK(!history.CanUndo());
   CHECK(!history.CanRedo());
   CHECK(history.Undo() == nullptr);
   CHECK(history.Redo() == nullptr);
   CHECK(history.GetUndoLabel().empty());
   CHECK(history.GetRedoLabel().empty());

   looper::EditorAction moveAction;
   moveAction.kind = looper::EditorAction::Kind::EditObjects;
   moveAction.label = "Move Object";
   moveAction.beforeObjects.push_back(MakeSnapshot(10U, "Lamp", {0.0f, 0.0f}));
   moveAction.afterObjects.push_back(MakeSnapshot(10U, "Lamp", {100.0f, 50.0f}));
   history.Push(std::move(moveAction));

   CHECK(history.CanUndo());
   CHECK(!history.CanRedo());
   CHECK(history.Size() == 1U);
   CHECK(history.Cursor() == 1U);
   CHECK(history.GetUndoLabel() == "Move Object");

   looper::EditorAction lightingAction;
   lightingAction.kind = looper::EditorAction::Kind::LevelLighting;
   lightingAction.label = "Change Ambient Light";
   lightingAction.beforeLighting.ambient = 0.1f;
   lightingAction.afterLighting.ambient = 0.5f;
   history.Push(std::move(lightingAction));

   CHECK(history.Size() == 2U);
   CHECK(history.Cursor() == 2U);
   CHECK(history.GetUndoLabel() == "Change Ambient Light");

   const auto* undone1 = history.Undo();
   CHECK(undone1 != nullptr);
   CHECK(undone1->kind == looper::EditorAction::Kind::LevelLighting);
   CHECK(looper::FloatEqual(undone1->beforeLighting.ambient, 0.1f));
   CHECK(history.CanUndo());
   CHECK(history.CanRedo());
   CHECK(history.GetUndoLabel() == "Move Object");
   CHECK(history.GetRedoLabel() == "Change Ambient Light");

   const auto* undone2 = history.Undo();
   CHECK(undone2 != nullptr);
   CHECK(undone2->kind == looper::EditorAction::Kind::EditObjects);
   CHECK(!history.CanUndo());
   CHECK(history.CanRedo());
   CHECK(history.Undo() == nullptr);

   const auto* redone1 = history.Redo();
   CHECK(redone1 != nullptr);
   CHECK(redone1->label == "Move Object");
   CHECK(history.CanUndo());
   CHECK(history.CanRedo());

   const auto* redone2 = history.Redo();
   CHECK(redone2 != nullptr);
   CHECK(redone2->label == "Change Ambient Light");
   CHECK(!history.CanRedo());
   CHECK(history.Redo() == nullptr);
}

void
TestBranchingClearsRedoTail()
{
   looper::EditorHistory history;

   for (int i = 0; i < 3; ++i)
   {
      looper::EditorAction action;
      action.kind = looper::EditorAction::Kind::CreateObjects;
      action.label = "Step " + std::to_string(i);
      history.Push(std::move(action));
   }

   CHECK(history.Undo() != nullptr);
   CHECK(history.Undo() != nullptr);
   CHECK(history.Cursor() == 1U);
   CHECK(history.CanRedo());

   looper::EditorAction branchAction;
   branchAction.kind = looper::EditorAction::Kind::DeleteObjects;
   branchAction.label = "Branch Edit";
   history.Push(std::move(branchAction));

   CHECK(history.Size() == 2U);
   CHECK(history.Cursor() == 2U);
   CHECK(!history.CanRedo());
   CHECK(history.GetUndoLabel() == "Branch Edit");

   const auto* firstUndo = history.Undo();
   CHECK(firstUndo != nullptr && firstUndo->label == "Branch Edit");
   const auto* secondUndo = history.Undo();
   CHECK(secondUndo != nullptr && secondUndo->label == "Step 0");
   CHECK(!history.CanUndo());
}

void
TestMaxHistoryEvictionAndClear()
{
   looper::EditorHistory history;
   constexpr size_t kExtra = 15U;
   constexpr size_t kTotal = looper::EditorHistory::MAX_HISTORY + kExtra;

   for (size_t i = 0; i < kTotal; ++i)
   {
      looper::EditorAction action;
      action.kind = looper::EditorAction::Kind::EditObjects;
      action.label = "Action " + std::to_string(i);
      history.Push(std::move(action));
   }

   CHECK(history.Size() == looper::EditorHistory::MAX_HISTORY);
   CHECK(history.Cursor() == looper::EditorHistory::MAX_HISTORY);
   CHECK(history.GetUndoLabel() == ("Action " + std::to_string(kTotal - 1U)));

   const looper::EditorAction* oldest = nullptr;
   size_t undoCount = 0U;
   while (const auto* action = history.Undo())
   {
      oldest = action;
      ++undoCount;
   }

   CHECK(undoCount == looper::EditorHistory::MAX_HISTORY);
   CHECK(oldest != nullptr && oldest->label == ("Action " + std::to_string(kExtra)));

   history.Clear();
   CHECK(history.Size() == 0U);
   CHECK(history.Cursor() == 0U);
   CHECK(!history.CanUndo());
   CHECK(!history.CanRedo());
}

void
TestSnapshotEquality()
{
   const auto base = MakeSnapshot(42U, "Car", {12.0f, 34.0f});
   auto copy = base;
   CHECK(looper::ObjectSnapshotsEqual(base, copy));

   copy.position.x += 1.0f;
   CHECK(!looper::ObjectSnapshotsEqual(base, copy));
   copy.position = base.position;
   CHECK(looper::ObjectSnapshotsEqual(base, copy));

   copy.lighting.hideSprite = true;
   CHECK(!looper::ObjectSnapshotsEqual(base, copy));
   copy.lighting.hideSprite = false;

   copy.lighting.ignoreHostOccluder = true;
   CHECK(!looper::ObjectSnapshotsEqual(base, copy));
   copy.lighting.ignoreHostOccluder = false;

   copy.lighting.lightElevation = 0.75f;
   CHECK(!looper::ObjectSnapshotsEqual(base, copy));
   copy.lighting.lightElevation = base.lighting.lightElevation;
   CHECK(looper::ObjectSnapshotsEqual(base, copy));

   copy.blocksFov = true;
   CHECK(!looper::ObjectSnapshotsEqual(base, copy));
   copy.blocksFov = false;
   CHECK(looper::ObjectSnapshotsEqual(base, copy));

   copy.enemyWeapon = looper::WeaponType::MASTIFF;
   CHECK(!looper::ObjectSnapshotsEqual(base, copy));
   copy.enemyWeapon = base.enemyWeapon;
   CHECK(looper::ObjectSnapshotsEqual(base, copy));

   copy.playerWeapons = {"Mastiff"};
   CHECK(!looper::ObjectSnapshotsEqual(base, copy));
   copy.playerWeapons = base.playerWeapons;
   CHECK(looper::ObjectSnapshotsEqual(base, copy));

   auto attached = looper::MakeDefaultAttachedLightSpec();
   attached.name = "Torch";
   attached.localOffset = {18.0f, -6.0f};
   copy.attachedEmitters.push_back(attached);
   CHECK(!looper::ObjectSnapshotsEqual(base, copy));
   auto copyWithEmitter = copy;
   CHECK(looper::ObjectSnapshotsEqual(copy, copyWithEmitter));
   copyWithEmitter.attachedEmitters.at(0).light.strength += 2.0f;
   CHECK(!looper::ObjectSnapshotsEqual(copy, copyWithEmitter));
   copy.attachedEmitters.clear();
   CHECK(looper::ObjectSnapshotsEqual(base, copy));

   looper::ObjectSnapshot emitterSnap;
   emitterSnap.id = (static_cast< looper::Object::ID >(looper::ObjectType::EMITTER) << 32U) + 1U;
   emitterSnap.type = looper::ObjectType::EMITTER;
   emitterSnap.name = "Street Light";
   emitterSnap.position = {10.0f, 20.0f};
   emitterSnap.size = {24.0f, 24.0f};
   emitterSnap.emitterSpec = looper::MakeDefaultStandaloneLightSpec();
   auto emitterSnapCopy = emitterSnap;
   CHECK(looper::ObjectSnapshotsEqual(emitterSnap, emitterSnapCopy));
   emitterSnapCopy.emitterSpec.light.coneAngle = 60.0f;
   CHECK(!looper::ObjectSnapshotsEqual(emitterSnap, emitterSnapCopy));

   const looper::AnimationPoint pt(
      42U, {100.0f, 200.0f}, looper::time::seconds(2.0f), looper::time::seconds(0.5f),
      looper::AnimationPoint::RotationMode::Relative, 90.0f, looper::time::seconds(0.25f));
   copy.animationPoints.push_back(pt);
   CHECK(!looper::ObjectSnapshotsEqual(base, copy));

   auto copy2 = copy;
   CHECK(looper::ObjectSnapshotsEqual(copy, copy2));
   copy2.animationPoints.at(0).m_pauseDuration = looper::time::seconds(1.5f);
   CHECK(!looper::ObjectSnapshotsEqual(copy, copy2));

   const looper::renderer::LightingSettings l1;
   looper::renderer::LightingSettings l2;
   CHECK(looper::LightingSettingsEqual(l1, l2));
   l2.bounce = 0.4f;
   CHECK(!looper::LightingSettingsEqual(l1, l2));

   const looper::renderer::FogOfWarSettings f1;
   looper::renderer::FogOfWarSettings f2;
   CHECK(looper::renderer::FogOfWarSettingsEqual(f1, f2));
   f2.wallRevealDepth = 80.0f;
   CHECK(!looper::renderer::FogOfWarSettingsEqual(f1, f2));

   looper::EditorHistory fogHistory;
   looper::EditorAction fogAction;
   fogAction.kind = looper::EditorAction::Kind::LevelFogOfWar;
   fogAction.label = "Change Wall Reveal Depth";
   fogAction.beforeFogOfWar = f1;
   fogAction.afterFogOfWar = f2;
   fogHistory.Push(std::move(fogAction));
   const auto* undoneFog = fogHistory.Undo();
   CHECK(undoneFog != nullptr && undoneFog->kind == looper::EditorAction::Kind::LevelFogOfWar);
   CHECK(looper::renderer::FogOfWarSettingsEqual(undoneFog->beforeFogOfWar, f1));
   const auto* redoneFog = fogHistory.Redo();
   CHECK(redoneFog != nullptr
         && looper::renderer::FogOfWarSettingsEqual(redoneFog->afterFogOfWar, f2));
}

void
TestSelectionAndTransformTargets()
{
   looper::Object::ID primary = 42U;
   std::vector< looper::Object::ID > selection = {42U, 17U};
   const auto scale = looper::TransformTargets(primary, selection, true);
   CHECK(std::ranges::equal(scale, selection));
   const auto move = looper::TransformTargets(primary, selection, false);
   CHECK(move.size() == 1U && move.front() == primary);

   // Undo creation of the primary after Ctrl-clicking another object.
   looper::RemoveFromSelection(42U, primary, selection);
   CHECK(primary == looper::Object::INVALID_ID);
   CHECK(selection.size() == 1U && selection.front() == 17U);
   CHECK(std::ranges::equal(looper::TransformTargets(primary, selection, false), selection));
   looper::RemoveFromSelection(17U, primary, selection);
   CHECK(selection.empty());
}

void
TestPastePlacement()
{
   std::optional< glm::vec2 > offset;
   const glm::vec2 cursor{100.0f, 60.0f};
   CHECK(looper::PastePosition({10.0f, 5.0f}, cursor, offset) == cursor);
   CHECK(looper::PastePosition({50.0f, 5.0f}, cursor, offset) == glm::vec2(140.0f, 60.0f));

   offset.reset();
   CHECK(looper::PastePosition(cursor, cursor, offset) == cursor);
   const glm::vec2 next{10.0f, 5.0f};
   CHECK(looper::PastePosition(next, cursor, offset) == next);
}

void
TestScrubbedPathRoundTrip()
{
   constexpr looper::Object::ID id = 42U;
   looper::Animatable path(looper::Animatable::ANIMATION_TYPE::LOOP);
   path.SetAnimationStartLocation({50.0f, 10.0f});
   path.GetStartAnimationPoint().m_parent = id;
   path.SetAnimationKeypoints({looper::AnimationPoint(id, {150.0f, 10.0f},
                                                     looper::time::seconds(2.0f))});
   path.UpdateAnimationData();
   looper::PathAnimationController preview;
   preview.TrackForScrub(id, 0.25f);
   const auto delta = path.SetAnimation(looper::time::milliseconds(1000));
   const auto position = path.GetAnimationStartLocation() + delta;
   CHECK(looper::FloatEqual(position.x, 100.0f));

   auto snapshot = MakeSnapshot(id, "Car", position);
   snapshot.CapturePath(path, position, 1.0f, preview.InitialRotation(id));
   looper::Animatable restored(looper::Animatable::ANIMATION_TYPE::REVERSABLE);
   snapshot.RestorePath(restored, 0.0f);
   CHECK(restored.GetAnimationStartLocation() == glm::vec2(50.0f, 10.0f));
   const auto rotation = restored.GetAnimationStartRotation();
   CHECK(rotation.has_value() && looper::FloatEqual(*rotation, 0.25f));
   CHECK(restored.GetStartAnimationPoint().m_parent == id);
   CHECK(restored.GetAnimationKeypoints().at(0).m_parent == id);
   auto roundTrip = snapshot;
   roundTrip.CapturePath(restored, restored.GetAnimationStartLocation(), 0.25f, std::nullopt);
   CHECK(looper::ObjectSnapshotsEqual(snapshot, roundTrip));
}

void
TestGroupReplay()
{
   std::vector< std::string > menu = {"Create New", "Default", "Lights", "Empty"};
   looper::GroupSnapshot::Members groups = {{"Default", {1U}}, {"Lights", {2U, 3U}}};
   const looper::GroupSnapshot original{
      .names = menu,
      .memberships = {{2U, "Lights"}, {3U, "Lights"}},
   };
   const looper::GroupSnapshot renamed{
      .names = {"Create New", "Default", "Lamps", "Empty"},
      .memberships = {{2U, "Lamps"}, {3U, "Lamps"}},
   };
   const looper::GroupSnapshot removed{
      .names = {"Create New", "Default", "Empty"},
      .memberships = {{2U, "Default"}, {3U, "Default"}},
   };
   renamed.ApplyTo(menu, groups);
   CHECK(!groups.contains("Lights") && groups.at("Lamps").size() == 2U);
   removed.ApplyTo(menu, groups);
   CHECK(!groups.contains("Lamps") && groups.at("Default").size() == 3U);
   renamed.ApplyTo(menu, groups);
   original.ApplyTo(menu, groups);
   CHECK(menu == original.names);
   CHECK(groups.at("Default").size() == 1U && groups.at("Default").front() == 1U);
   CHECK(groups.at("Lights").size() == 2U);
   CHECK(!groups.contains("Lamps"));
   renamed.ApplyTo(menu, groups);
   removed.ApplyTo(menu, groups);
   CHECK(groups.at("Default").size() == 3U);
}

} // namespace

int
main()
{
   TestBasicUndoRedo();
   TestBranchingClearsRedoTail();
   TestMaxHistoryEvictionAndClear();
   TestSnapshotEquality();
   TestSelectionAndTransformTargets();
   TestPastePlacement();
   TestScrubbedPathRoundTrip();
   TestGroupReplay();

   if (gFailures != 0)
   {
      std::cerr << gFailures << " editor_history test(s) failed\n";
      return EXIT_FAILURE;
   }

   std::cout << "All editor_history tests passed\n";
   return EXIT_SUCCESS;
}
