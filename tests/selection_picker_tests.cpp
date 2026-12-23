#include "game/selection_picker.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

void
Require(bool condition, std::string_view message)
{
   if (!condition)
   {
      throw std::runtime_error(std::string{message});
   }
}

void
TestOrderingTopmostLayerAndSameLayerOrder()
{
   // Layer 1 is visually on top of layer 3, which is on top of layer 6.
   // Within a layer, higher layerIdx is drawn later (visually on top).
   const auto ordered = looper::SortPickCandidates({
      {.id = 100, .layer = 6, .layerIdx = 2},
      {.id = 101, .layer = 1, .layerIdx = 5},
      {.id = 102, .layer = 3, .layerIdx = 1},
      {.id = 103, .layer = 1, .layerIdx = 12},
      {.id = 104, .layer = 3, .layerIdx = 8},
      {.id = 105, .layer = 1, .layerIdx = 9},
      {.id = 103, .layer = 1, .layerIdx = 12}, // duplicate ID should be deduplicated
   });

   const std::vector< looper::Object::ID > expected = {103, 105, 101, 104, 102, 100};
   Require(ordered == expected,
           "Candidates must sort by lowest layer first, then highest layerIdx within each layer");
}

void
TestCyclingSameLayerBeforeLowerLayer()
{
   const auto stack = looper::SortPickCandidates({
      {.id = 10, .layer = 1, .layerIdx = 20}, // top of layer 1
      {.id = 11, .layer = 1, .layerIdx = 10}, // second on layer 1
      {.id = 20, .layer = 4, .layerIdx = 30}, // top of layer 4
      {.id = 21, .layer = 4, .layerIdx = 5},  // second on layer 4
      {.id = 30, .layer = 8, .layerIdx = 1},  // layer 8
   });

   std::vector< looper::Object::ID > lastHits;
   looper::Object::ID selected = looper::Object::INVALID_ID;

   // Click 1: initial click selects topmost sprite on topmost layer.
   selected = looper::SelectNextPickCandidate(stack, selected, lastHits, false);
   Require(selected == 10, "First click must pick topmost sprite on topmost layer");

   // Click 2: stays on layer 1 to visit second overlapping sprite before dropping a layer.
   selected = looper::SelectNextPickCandidate(stack, selected, lastHits, false);
   Require(selected == 11, "Second click must pick next sprite on the same layer");

   // Click 3: all layer 1 sprites visited -> steps down to layer 4 topmost.
   selected = looper::SelectNextPickCandidate(stack, selected, lastHits, false);
   Require(selected == 20, "Third click must move down to next lower layer");

   // Click 4: second sprite on layer 4.
   selected = looper::SelectNextPickCandidate(stack, selected, lastHits, false);
   Require(selected == 21, "Fourth click must visit second sprite on layer 4");

   // Click 5: bottommost layer 8 sprite.
   selected = looper::SelectNextPickCandidate(stack, selected, lastHits, false);
   Require(selected == 30, "Fifth click must reach layer 8 sprite");

   // Click 6: wraps back to topmost layer 1 sprite.
   selected = looper::SelectNextPickCandidate(stack, selected, lastHits, false);
   Require(selected == 10, "Cycling past bottommost sprite must wrap back to topmost");
}

void
TestNewStackResetsToTopmost()
{
   std::vector< looper::Object::ID > lastHits;
   // User previously clicked a huge floor (id=30, layer 8) over a block (id=40, layer 9).
   const std::vector< looper::Object::ID > floorStack = {30, 40};
   auto selected =
      looper::SelectNextPickCandidate(floorStack, looper::Object::INVALID_ID, lastHits, false);
   Require(selected == 30, "Initial floor click must select floor");

   // User now moves to a bench (id=5, layer 4) sitting on top of the same floor (id=30) and block.
   const std::vector< looper::Object::ID > benchStack = {5, 30, 40};
   selected = looper::SelectNextPickCandidate(benchStack, selected, lastHits, false);
   Require(selected == 5,
           "Clicking a different overlapping stack must start from its topmost sprite");

   // Clicking again on the bench cycles down to the floor beneath it.
   selected = looper::SelectNextPickCandidate(benchStack, selected, lastHits, false);
   Require(selected == 30, "Second click on bench must cycle down to floor");
}

void
TestGuiSelectionAndGroupSelectAndEmptyHits()
{
   std::vector< looper::Object::ID > lastHits;
   const std::vector< looper::Object::ID > stack = {10, 20, 30};

   // If topmost sprite was already selected from GUI (lastHits empty), clicking it cycles down.
   auto selected = looper::SelectNextPickCandidate(stack, 10, lastHits, false);
   Require(selected == 20, "Clicking already-selected topmost sprite must advance to sprite below");

   // Ctrl+click (groupSelect) always returns topmost and clears cycle history.
   selected = looper::SelectNextPickCandidate(stack, 20, lastHits, true);
   Require(selected == 10 && lastHits.empty(),
           "Group select must return topmost sprite without cycling");

   // Single sprite at click position stays selected on repeat clicks.
   const std::vector< looper::Object::ID > single = {42};
   selected = looper::SelectNextPickCandidate(single, 42, lastHits, false);
   Require(selected == 42, "Single sprite repeat click must keep it selected");

   // Empty hit list clears history and returns INVALID_ID.
   selected = looper::SelectNextPickCandidate({}, 42, lastHits, false);
   Require(selected == looper::Object::INVALID_ID && lastHits.empty(),
           "Empty hits must return INVALID_ID and clear lastClickHits");
}

} // namespace

int
main()
try
{
   TestOrderingTopmostLayerAndSameLayerOrder();
   TestCyclingSameLayerBeforeLowerLayer();
   TestNewStackResetsToTopmost();
   TestGuiSelectionAndGroupSelectAndEmptyHits();
   std::cout << "Selection picker layering and cycling tests passed\n";
   return EXIT_SUCCESS;
}
catch (const std::exception& error)
{
   std::cerr << error.what() << '\n';
   return EXIT_FAILURE;
}
catch (...)
{
   std::cerr << "Unexpected exception\n";
   return EXIT_FAILURE;
}
