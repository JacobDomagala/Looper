#include "editor_history.hpp"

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

   looper::AnimationPoint pt(
      42U, {100.0f, 200.0f}, looper::time::seconds(2.0f), looper::time::seconds(0.5f),
      looper::AnimationPoint::RotationMode::Relative, 90.0f, looper::time::seconds(0.25f));
   copy.animationPoints.push_back(pt);
   CHECK(!looper::ObjectSnapshotsEqual(base, copy));

   auto copy2 = copy;
   CHECK(looper::ObjectSnapshotsEqual(copy, copy2));
   copy2.animationPoints.at(0).m_pauseDuration = looper::time::seconds(1.5f);
   CHECK(!looper::ObjectSnapshotsEqual(copy, copy2));

   looper::renderer::LightingSettings l1;
   looper::renderer::LightingSettings l2;
   CHECK(looper::LightingSettingsEqual(l1, l2));
   l2.bounce = 0.4f;
   CHECK(!looper::LightingSettingsEqual(l1, l2));
}

} // namespace

int
main()
{
   TestBasicUndoRedo();
   TestBranchingClearsRedoTail();
   TestMaxHistoryEvictionAndClear();
   TestSnapshotEquality();

   if (gFailures != 0)
   {
      std::cerr << gFailures << " editor_history test(s) failed\n";
      return EXIT_FAILURE;
   }

   std::cout << "All editor_history tests passed\n";
   return EXIT_SUCCESS;
}
