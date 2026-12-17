#include "game/animatable.hpp"
#include "path_animation_controller.hpp"

#include <cmath>
#include <cstdlib>
#include <glm/glm.hpp>
#include <iostream>
#include <stdexcept>
#include <unordered_map>
#include <vector>

using namespace looper;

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
VecNear(const glm::vec2& a, const glm::vec2& b, float eps = 1e-2f)
{
   return glm::length(a - b) <= eps;
}

void
TestAnimatableSafetyGuards()
{
   Animatable empty(Animatable::ANIMATION_TYPE::REVERSABLE);
   empty.SetAnimationStartLocation({50.0f, 75.0f});

   Require(!empty.HasAnimation(), "Empty Animatable must report HasAnimation() == false");
   Require(empty.GetAnimationDuration().count() == 0, "Empty Animatable duration must be 0");
   Require(VecNear(empty.Animate(time::milliseconds(16.0f)), {0.0f, 0.0f}),
           "Empty Animatable Animate() must return zero");
   Require(VecNear(empty.SetAnimation(time::milliseconds(500.0f)), {0.0f, 0.0f}),
           "Empty Animatable SetAnimation() must return zero");
   empty.UpdateAnimationData();

   // Zero-duration keypoints must not divide by zero or infinite-loop
   Animatable zeroDur(Animatable::ANIMATION_TYPE::LOOP);
   zeroDur.SetAnimationStartLocation({10.0f, 20.0f});
   zeroDur.SetAnimationKeypoints({
      AnimationPoint(1, {100.0f, 20.0f}, time::seconds(0)),
      AnimationPoint(1, {100.0f, 120.0f}, time::seconds(0)),
   });
   Require(zeroDur.HasAnimation(), "Zero-duration Animatable still has keypoints");
   Require(VecNear(zeroDur.Animate(time::milliseconds(16.0f)), {0.0f, 0.0f}),
           "Zero-duration Animatable Animate() must safely return zero");
   Require(VecNear(zeroDur.SetAnimation(time::milliseconds(500.0f)), {0.0f, 0.0f}),
           "Zero-duration Animatable SetAnimation() must safely return zero");
}

void
TestAnimatableReversableNoDrift()
{
   Animatable anim(Animatable::ANIMATION_TYPE::REVERSABLE);
   const glm::vec2 startPos = {100.0f, 200.0f};
   const glm::vec2 pt1 = {200.0f, 200.0f};
   const glm::vec2 pt2 = {200.0f, 400.0f};
   anim.SetAnimationStartLocation(startPos);
   anim.SetAnimationKeypoints({
      AnimationPoint(10, pt1, time::seconds(1)),
      AnimationPoint(10, pt2, time::seconds(2)),
   });

   Require(anim.GetAnimationDuration() == time::seconds(6),
           "Reversable duration must be 2x forward duration");

   glm::vec2 pos = startPos;
   bool reachedPt1 = false;
   bool reachedPt2 = false;
   int finishedCycles = 0;

   // Run with exact 20ms ticks (50 FPS): 3 full cycles = 18s = 900 frames
   const auto dt = time::milliseconds(20.0f);
   for (int frame = 0; frame < 50 * 18; ++frame)
   {
      pos += anim.Animate(dt);
      if (VecNear(pos, pt1, 2.0f))
      {
         reachedPt1 = true;
      }
      if (VecNear(pos, pt2, 2.0f))
      {
         reachedPt2 = true;
      }
      if (anim.AnimationFinished())
      {
         ++finishedCycles;
         Require(VecNear(pos, startPos, 0.5f),
                 "Reversable animation must return accurately to start position on cycle finish");
         pos = anim.GetAnimationStartLocation();
      }
   }

   Require(reachedPt1, "Reversable animation must reach waypoint 1");
   Require(reachedPt2, "Reversable animation must reach waypoint 2");
   Require(finishedCycles == 3, "18s run of 6s reversable animation must finish 3 cycles");

   // Also verify non-dividing 60 FPS ticks (16.6667ms) complete cycles with zero position drift
   anim.ResetAnimation();
   pos = startPos;
   int fps60Cycles = 0;
   const auto dt60 = time::milliseconds(1000.0f / 60.0f);
   for (int frame = 0; frame < 60 * 13; ++frame)
   {
      pos += anim.Animate(dt60);
      if (anim.AnimationFinished())
      {
         ++fps60Cycles;
         Require(VecNear(pos, startPos, 0.5f),
                 "60 FPS reversable animation must return accurately to start position");
         pos = anim.GetAnimationStartLocation();
      }
   }
   Require(fps60Cycles >= 2, "13s run at 60 FPS must complete at least 2 full 6s cycles");
}

void
TestAnimatableLoopMultiCycle()
{
   Animatable anim(Animatable::ANIMATION_TYPE::LOOP);
   const glm::vec2 startPos = {10.0f, 20.0f};
   const glm::vec2 pt1 = {130.0f, 20.0f};
   const glm::vec2 pt2 = {130.0f, 100.0f};
   anim.SetAnimationStartLocation(startPos);
   anim.SetAnimationKeypoints({
      AnimationPoint(20, pt1, time::seconds(1)),
      AnimationPoint(20, pt2, time::seconds(1)),
   });

   Require(anim.GetAnimationDuration() == time::seconds(2),
           "Loop duration must equal forward duration");

   glm::vec2 pos = startPos;
   int finishedCycles = 0;
   const auto dt = time::milliseconds(20.0f);

   // 5 cycles = 10s = 500 frames at 20ms/frame
   for (int frame = 0; frame < 500; ++frame)
   {
      pos += anim.Animate(dt);
      if (anim.AnimationFinished())
      {
         ++finishedCycles;
         Require(VecNear(pos, pt2, 0.5f),
                 "Loop animation must reach final waypoint before wrapping");
         pos = anim.GetAnimationStartLocation();
      }
   }

   Require(finishedCycles == 5, "10s run of 2s loop animation must finish 5 cycles");
   Require(VecNear(pos, startPos, 0.5f),
           "Loop animation must wrap to start position with no drift");
}

void
TestAnimatableScrubbingAndMutation()
{
   Animatable anim(Animatable::ANIMATION_TYPE::REVERSABLE);
   const glm::vec2 startPos = {0.0f, 0.0f};
   anim.SetAnimationStartLocation(startPos);
   const auto node1 = anim.CreateAnimationNode(30, {100.0f, 0.0f});
   auto& pts = anim.GetAnimationKeypoints();
   pts.at(0).m_end = {100.0f, 0.0f};
   pts.at(0).m_timeDuration = time::seconds(2);
   anim.ResetAnimation();

   const auto atStart = anim.SetAnimation(time::milliseconds(0.0f));
   Require(VecNear(atStart, {0.0f, 0.0f}), "Scrub to 0ms must be at origin");
   Require(std::abs(anim.GetTotalTimeElapsed().count() - 0.0f) < 1e-3f,
           "GetTotalTimeElapsed must be 0ms after scrubbing to 0");

   const auto atHalfForward = anim.SetAnimation(time::milliseconds(1000.0f));
   Require(VecNear(atHalfForward, {50.0f, 0.0f}), "Scrub to 1000ms must be halfway forward");
   Require(std::abs(anim.GetTotalTimeElapsed().count() - 1000.0f) < 1e-3f,
           "GetTotalTimeElapsed must match scrubbed time");

   const auto atPeak = anim.SetAnimation(time::milliseconds(2000.0f));
   Require(VecNear(atPeak, {100.0f, 0.0f}), "Scrub to 2000ms must be at endpoint");

   const auto atHalfBack = anim.SetAnimation(time::milliseconds(3000.0f));
   Require(VecNear(atHalfBack, {50.0f, 0.0f}), "Scrub to 3000ms must be halfway back");

   const auto atEnd = anim.SetAnimation(time::milliseconds(4000.0f));
   Require(VecNear(atEnd, {0.0f, 0.0f}), "Scrub to 4000ms must return to start");

   // Out-of-bounds scrubbing clamps cleanly
   const auto clampedHigh = anim.SetAnimation(time::milliseconds(99999.0f));
   Require(VecNear(clampedHigh, {0.0f, 0.0f}), "Scrub past end must clamp cleanly");
   Require(std::abs(anim.GetTotalTimeElapsed().count() - 4000.0f) < 1e-3f,
           "Clamped elapsed time must equal total duration");

   // Deleting the only node leaves animatable safely empty
   anim.DeleteAnimationNode(node1.GetID());
   Require(!anim.HasAnimation(), "Deleting the only node must clear HasAnimation()");
   Require(VecNear(anim.Animate(time::milliseconds(16.0f)), {0.0f, 0.0f}),
           "Animating after deleting last node must return zero safely");
}

void
TestPathAnimationControllerMultipleObjects()
{
   PathAnimationController controller;
   constexpr Object::ID enemyA = 101;
   constexpr Object::ID enemyB = 102;
   constexpr Object::ID enemyC = 103;

   Require(!controller.IsGlobalPreviewEnabled(), "Global preview must default to false");
   Require(!controller.HasActiveAnimations(), "Fresh controller must have no active animations");

   // Individual multi-object playback (A and B simultaneously)
   Require(controller.ToggleObject(enemyA, 0.5f), "ToggleObject on A must activate A");
   Require(controller.ToggleObject(enemyB, 1.25f), "ToggleObject on B must activate B");
   Require(controller.IsActive(enemyA) && controller.IsActive(enemyB)
              && !controller.IsActive(enemyC),
           "A and B must animate simultaneously without cancelling each other");
   Require(controller.GetActiveCount() == 2U, "Active count must be 2");
   Require(!controller.IsGlobalPreviewEnabled(),
           "Per-object activation must not force global preview flag on");

   // Global preview enables remaining objects while preserving A & B's original rotations
   controller.SetGlobalPreview(true);
   controller.StartObject(enemyA, 2.5f); // mid-patrol rotation should NOT overwrite 0.5f
   controller.StartObject(enemyB, 3.0f); // mid-patrol rotation should NOT overwrite 1.25f
   controller.StartObject(enemyC, -0.75f);
   Require(controller.IsGlobalPreviewEnabled(), "Global preview must be enabled");
   Require(controller.GetActiveCount() == 3U, "All 3 objects must be active under global preview");

   // Pausing one object keeps others running and preserves global preview flag
   Require(!controller.ToggleObject(enemyB, 3.1f), "ToggleObject on active B must pause B");
   Require(controller.IsActive(enemyA) && !controller.IsActive(enemyB)
              && controller.IsActive(enemyC),
           "Pausing B must not stop A or C");
   Require(controller.IsTracked(enemyB),
           "Paused B must stay tracked so Reset restores initial pose");
   Require(controller.IsGlobalPreviewEnabled(),
           "Global preview must remain enabled while other objects are still active");

   // Manual rotation update pauses the object and updates stored initial rotation
   controller.UpdateInitialRotation(enemyC, 0.25f);
   Require(!controller.IsActive(enemyC), "Manual rotation must pause active animation on C");

   // Resetting single object restores its original rotation
   const auto resetA = controller.TakeResetRotation(enemyA);
   Require(resetA.has_value() && std::abs(*resetA - 0.5f) < 1e-5f,
           "Resetting A must restore original 0.5f rotation, not mid-patrol 2.5f");
   Require(!controller.IsTracked(enemyA), "Reset A must no longer be tracked");
   Require(!controller.IsGlobalPreviewEnabled(),
           "Global preview must auto-disable once no objects remain active");

   // TakeAllForReset returns remaining tracked objects with original/updated rotations
   const auto allReset = controller.TakeAllForReset();
   std::unordered_map< Object::ID, float > resetMap(allReset.begin(), allReset.end());
   Require(resetMap.size() == 2U, "B and C must both be returned by TakeAllForReset");
   Require(std::abs(resetMap.at(enemyB) - 1.25f) < 1e-5f, "B must restore original 1.25f rotation");
   Require(std::abs(resetMap.at(enemyC) - 0.25f) < 1e-5f,
           "C must restore manually updated 0.25f rotation");
   Require(!controller.HasActiveAnimations() && !controller.IsTracked(enemyB),
           "TakeAllForReset must clear controller");

   // Scrubbing tracks object without starting playback; Remove cleans up deleted objects
   controller.TrackForScrub(enemyA, -1.0f);
   Require(controller.IsTracked(enemyA) && !controller.IsActive(enemyA),
           "TrackForScrub must track without activating");
   controller.Remove(enemyA);
   Require(!controller.IsTracked(enemyA), "Remove must erase deleted object");
}

} // namespace

int
main()
{
   try
   {
      TestAnimatableSafetyGuards();
      TestAnimatableReversableNoDrift();
      TestAnimatableLoopMultiCycle();
      TestAnimatableScrubbingAndMutation();
      TestPathAnimationControllerMultipleObjects();
      std::cout << "All path animation tests passed!\n";
      return EXIT_SUCCESS;
   }
   catch (const std::exception& ex)
   {
      std::cerr << "path_animation_tests failed: " << ex.what() << '\n';
      return EXIT_FAILURE;
   }
}
