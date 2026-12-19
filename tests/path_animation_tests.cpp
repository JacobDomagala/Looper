#include "game/animatable.hpp"
#include "path_animation_controller.hpp"

#include <cmath>
#include <cstdlib>
#include <glm/glm.hpp>
#include <iostream>
#include <numbers>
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

bool
AngleNear(float a, float b, float eps = 1e-2f)
{
   const float diff = std::remainder(a - b, 2.0f * std::numbers::pi_v< float >);
   return std::abs(diff) <= eps;
}

bool
FloatNear(float a, float b, float eps = 1e-3f)
{
   return std::abs(a - b) <= eps;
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

void
TestPauseThenRelativeRotation()
{
   Animatable anim(Animatable::ANIMATION_TYPE::LOOP);
   const glm::vec2 startPos = {0.0f, 0.0f};
   const glm::vec2 pt1 = {100.0f, 0.0f}; // East (0 deg)
   anim.SetAnimationStartLocation(startPos);
   anim.SetAnimationKeypoints({
      AnimationPoint(40, pt1, time::seconds(1.0f), time::seconds(1.0f),
                     AnimationPoint::RotationMode::Relative, 90.0f, time::seconds(1.0f)),
   });

   Require(FloatNear(anim.GetAnimationDuration().count(), 3.0f),
           "Duration must be move(1s) + pause(1s) + rotate(1s) = 3s");

   // Scrub during MOVE (0.5s)
   const auto moveOff = anim.SetAnimation(time::milliseconds(500.0f));
   Require(VecNear(moveOff, {50.0f, 0.0f}), "Halfway through move must be at (50, 0)");
   Require(anim.GetAnimationPhase() == Animatable::AnimationPhase::MOVING,
           "Phase at 0.5s must be MOVING");
   Require(anim.GetAnimationRotation().has_value()
              && AngleNear(*anim.GetAnimationRotation(), 0.0f),
           "Heading during East move must be 0 rad");

   // Scrub during PAUSE (1.5s) — must pause BEFORE rotating
   const auto pauseOff = anim.SetAnimation(time::milliseconds(1500.0f));
   Require(VecNear(pauseOff, pt1), "Position during pause must hold at waypoint");
   Require(anim.GetAnimationPhase() == Animatable::AnimationPhase::PAUSED,
           "Phase at 1.5s must be PAUSED");
   Require(anim.GetAnimationRotation().has_value()
              && AngleNear(*anim.GetAnimationRotation(), 0.0f),
           "Heading during pause must remain at arrival heading before rotation starts");

   // Scrub during ROTATE (2.5s) — halfway through +90 deg rotation -> +45 deg
   const auto rotOff = anim.SetAnimation(time::milliseconds(2500.0f));
   Require(VecNear(rotOff, pt1), "Position during rotation must stay at waypoint");
   Require(anim.GetAnimationPhase() == Animatable::AnimationPhase::ROTATING,
           "Phase at 2.5s must be ROTATING");
   Require(anim.GetAnimationRotation().has_value()
              && AngleNear(*anim.GetAnimationRotation(), glm::radians(45.0f)),
           "Heading halfway through +90 deg relative rotation must be +45 deg");

   // Scrub at end (3.0s) -> +90 deg
   const auto endOff = anim.SetAnimation(time::milliseconds(3000.0f));
   Require(VecNear(endOff, pt1), "Position at end of rotation must stay at waypoint");
   Require(anim.GetAnimationRotation().has_value()
              && AngleNear(*anim.GetAnimationRotation(), glm::radians(90.0f)),
           "Heading at end of +90 deg relative rotation must be +90 deg");

   // Relative rotation > 180 deg must interpolate along the requested direction (+270 -> +135 mid)
   Animatable bigSpin(Animatable::ANIMATION_TYPE::LOOP);
   bigSpin.SetAnimationStartLocation(startPos);
   bigSpin.SetAnimationKeypoints({
      AnimationPoint(41, pt1, time::seconds(1.0f), time::seconds(0.0f),
                     AnimationPoint::RotationMode::Relative, 270.0f, time::seconds(2.0f)),
   });
   (void)bigSpin.SetAnimation(time::milliseconds(2000.0f));
   Require(bigSpin.GetAnimationPhase() == Animatable::AnimationPhase::ROTATING,
           "Big relative spin must be in ROTATING phase");
   Require(bigSpin.GetAnimationRotation().has_value()
              && AngleNear(*bigSpin.GetAnimationRotation(), glm::radians(135.0f)),
           "Halfway through +270 deg relative rotation must pass through +135 deg");

   // Incremental playback over 2 full cycles (6s at 20ms/frame = 300 frames)
   anim.ResetAnimation();
   glm::vec2 pos = startPos;
   int cycles = 0;
   bool sawPause = false;
   bool sawRotate = false;
   auto prevPhase = anim.GetAnimationPhase();
   for (int frame = 0; frame < 300; ++frame)
   {
      const auto delta = anim.Animate(time::milliseconds(20.0f));
      pos += delta;
      const auto phase = anim.GetAnimationPhase();
      if (phase == Animatable::AnimationPhase::PAUSED)
      {
         sawPause = true;
         Require(VecNear(pos, pt1, 1e-3f), "Position upon entering/during PAUSED must be at pt1");
         if (prevPhase == Animatable::AnimationPhase::PAUSED)
         {
            Require(VecNear(delta, {0.0f, 0.0f}, 1e-4f),
                    "Delta while remaining in PAUSED phase must be zero");
         }
      }
      if (phase == Animatable::AnimationPhase::ROTATING)
      {
         sawRotate = true;
         Require(VecNear(pos, pt1, 1e-3f), "Position during ROTATING must stay at pt1");
         Require(VecNear(delta, {0.0f, 0.0f}, 1e-4f), "Delta during ROTATING phase must be zero");
      }
      if (anim.AnimationFinished())
      {
         ++cycles;
         Require(VecNear(pos, pt1, 0.5f), "Cycle must finish accurately at waypoint");
         Require(anim.GetAnimationRotation().has_value()
                    && AngleNear(*anim.GetAnimationRotation(), glm::radians(90.0f), 0.05f),
                 "Finishing frame must retain final rotated heading");
         pos = anim.GetAnimationStartLocation();
         prevPhase = Animatable::AnimationPhase::MOVING;
      }
      else
      {
         prevPhase = phase;
      }
   }
   Require(sawPause && sawRotate, "Playback must visit both PAUSED and ROTATING phases");
   Require(cycles == 2, "6s playback of 3s loop must complete 2 cycles");
}

void
TestAbsoluteRotationShortestPathAndInstantSnap()
{
   // Arrival heading ~ +170 deg -> ABSOLUTE -170 deg must take shortest path (+20 deg via 180 deg)
   Animatable anim(Animatable::ANIMATION_TYPE::LOOP);
   const glm::vec2 startPos = {0.0f, 0.0f};
   const float arrivalRad = glm::radians(170.0f);
   const glm::vec2 pt1 = {std::cos(arrivalRad) * 100.0f, std::sin(arrivalRad) * 100.0f};
   anim.SetAnimationStartLocation(startPos);
   anim.SetAnimationKeypoints({
      AnimationPoint(50, pt1, time::seconds(1.0f), time::seconds(0.5f),
                     AnimationPoint::RotationMode::Absolute, -170.0f, time::seconds(1.0f)),
   });

   Require(FloatNear(anim.GetAnimationDuration().count(), 2.5f),
           "Absolute rotation segment duration must be 2.5s");

   // Halfway through rotation (t = 2.0s) -> 180 deg (pi or -pi)
   (void)anim.SetAnimation(time::milliseconds(2000.0f));
   Require(anim.GetAnimationPhase() == Animatable::AnimationPhase::ROTATING,
           "Phase at 2.0s must be ROTATING");
   Require(anim.GetAnimationRotation().has_value()
              && AngleNear(*anim.GetAnimationRotation(), std::numbers::pi_v< float >),
           "Shortest path from +170 deg to -170 deg must pass through 180 deg");

   // RotationMode::None must ignore stale rotationDuration
   Animatable noneMode(Animatable::ANIMATION_TYPE::LOOP);
   noneMode.SetAnimationStartLocation(startPos);
   noneMode.SetAnimationKeypoints({
      AnimationPoint(51, {100.0f, 0.0f}, time::seconds(1.0f), time::seconds(0.5f),
                     AnimationPoint::RotationMode::None, 90.0f, time::seconds(5.0f)),
   });
   Require(FloatNear(noneMode.GetAnimationDuration().count(), 1.5f),
           "RotationMode::None must not add rotationDuration to total duration");

   // Instant snap (rotationDuration == 0) must snap heading without adding duration
   Animatable snap(Animatable::ANIMATION_TYPE::LOOP);
   snap.SetAnimationStartLocation(startPos);
   snap.SetAnimationKeypoints({
      AnimationPoint(52, {100.0f, 0.0f}, time::seconds(1.0f), time::seconds(0.5f),
                     AnimationPoint::RotationMode::Absolute, -90.0f, time::seconds(0.0f)),
      AnimationPoint(52, {100.0f, 0.0f}, time::seconds(0.0f), time::seconds(1.0f),
                     AnimationPoint::RotationMode::None, 0.0f, time::seconds(0.0f)),
   });
   Require(FloatNear(snap.GetAnimationDuration().count(), 2.5f),
           "Zero-duration rotation must not add extra time");
   (void)snap.SetAnimation(time::milliseconds(2000.0f));
   Require(snap.GetAnimationPhase() == Animatable::AnimationPhase::PAUSED,
           "Second stationary waypoint must be in PAUSED phase");
   Require(snap.GetAnimationRotation().has_value()
              && AngleNear(*snap.GetAnimationRotation(), glm::radians(-90.0f)),
           "Instant snap rotation must carry heading into following stationary pause");
}

void
TestReversablePauseAndRotationAndTimeReversal()
{
   Animatable anim(Animatable::ANIMATION_TYPE::REVERSABLE);
   const glm::vec2 startPos = {0.0f, 0.0f};
   const glm::vec2 pt0 = {100.0f, 0.0f};
   const glm::vec2 pt1 = {100.0f, 200.0f};
   anim.SetAnimationStartLocation(startPos);
   anim.SetAnimationStartRotation(0.0f);
   anim.SetAnimationKeypoints({
      AnimationPoint(60, pt0, time::seconds(1.0f), time::seconds(0.5f),
                     AnimationPoint::RotationMode::Absolute, 90.0f, time::seconds(0.5f)),
      AnimationPoint(60, pt1, time::seconds(2.0f), time::seconds(1.0f),
                     AnimationPoint::RotationMode::Relative, 180.0f, time::seconds(0.5f)),
   });

   // Forward 0: 1 + 0.5 + 0.5 = 2.0s
   // Forward 1: 2 + 1.0 + 0.5 = 3.5s (cum 5.5s)
   // Reverse 1 (pt1 -> pt0, triggers pt0 pause+rotate): 2 + 0.5 + 0.5 = 3.0s (cum 8.5s)
   // Reverse 0 (pt0 -> start): 1.0s (cum 9.5s)
   Require(FloatNear(anim.GetAnimationDuration().count(), 9.5f),
           "Reversable duration must include interior waypoint pause/rotate on return pass");

   // Reverse arrival at pt0 (t = 7.75s = halfway through pt0's pause on return pass)
   const auto revPausePos = anim.SetAnimation(time::milliseconds(7750.0f));
   Require(VecNear(revPausePos, pt0), "Return pass pause must hold at interior waypoint pt0");
   Require(anim.GetAnimationPhase() == Animatable::AnimationPhase::PAUSED,
           "Return pass at 7.75s must be PAUSED at pt0");
   Require(anim.GetAnimationRotation().has_value()
              && AngleNear(*anim.GetAnimationRotation(), glm::radians(-90.0f)),
           "Return arrival heading from pt1 to pt0 must be South (-90 deg)");

   // Reverse rotation at pt0 (t = 8.49s -> nearly finished rotating to ABSOLUTE 90 deg)
   (void)anim.SetAnimation(time::milliseconds(8490.0f));
   Require(anim.GetAnimationPhase() == Animatable::AnimationPhase::ROTATING,
           "Return pass at 8.49s must be ROTATING at pt0");

   // Full cycle playback returns accurately to startPos
   anim.ResetAnimation();
   glm::vec2 pos = startPos;
   int finishedCycles = 0;
   for (int frame = 0; frame < 475; ++frame)
   {
      pos += anim.Animate(time::milliseconds(20.0f));
      anim.UpdateAnimation(false); // push state for time-reversal test
      if (anim.AnimationFinished())
      {
         ++finishedCycles;
         Require(VecNear(pos, startPos, 0.5f),
                 "Reversable animation with pause/rotate must return cleanly to start");
      }
   }
   Require(finishedCycles == 1, "9.5s run at 20ms/frame must finish 1 full cycle");

   // Stationary guard rotating from initial start rotation + time-reversal restore
   Animatable stationary(Animatable::ANIMATION_TYPE::LOOP);
   stationary.SetAnimationStartLocation({50.0f, 50.0f});
   stationary.SetAnimationStartRotation(glm::radians(30.0f));
   stationary.SetAnimationKeypoints({
      AnimationPoint(61, {50.0f, 50.0f}, time::seconds(0.0f), time::seconds(0.5f),
                     AnimationPoint::RotationMode::Relative, 60.0f, time::seconds(0.5f)),
   });
   stationary.UpdateAnimation(false);
   (void)stationary.Animate(time::milliseconds(250.0f)); // in PAUSED (30 deg)
   stationary.UpdateAnimation(false);
   const auto pausePhase = stationary.GetAnimationPhase();
   const auto pauseAngle = stationary.GetAnimationRotation();
   (void)stationary.Animate(time::milliseconds(500.0f)); // in ROTATING (60 deg)
   stationary.UpdateAnimation(false);
   Require(stationary.GetAnimationPhase() == Animatable::AnimationPhase::ROTATING,
           "Stationary guard must enter ROTATING phase");
   Require(stationary.GetAnimationRotation().has_value()
              && AngleNear(*stationary.GetAnimationRotation(), glm::radians(60.0f)),
           "Stationary guard must rotate from initial start rotation");

   // Rewind one pushed frame back into PAUSED state
   stationary.UpdateAnimation(true); // pop current (ROTATING)
   stationary.UpdateAnimation(true); // restore previous (PAUSED)
   Require(stationary.GetAnimationPhase() == pausePhase,
           "Time reversal must restore PAUSED phase");
   Require(stationary.GetAnimationRotation().has_value() && pauseAngle.has_value()
              && AngleNear(*stationary.GetAnimationRotation(), *pauseAngle),
           "Time reversal must restore previous rotation");
}

void
TestAnimationPointJsonSerialization()
{
   // Round-trip all fields
   const AnimationPoint original(70, {123.5f, -45.25f}, time::seconds(2.5f), time::seconds(1.25f),
                                 AnimationPoint::RotationMode::Absolute, -135.0f,
                                 time::seconds(0.75f));
   const auto serialized = WriteAnimationPoint(original);
   const auto loaded = ReadAnimationPoint(serialized, 70);

   Require(loaded.m_parent == 70, "Loaded parent ID must match");
   Require(VecNear(loaded.m_end, original.m_end, 1e-4f), "Loaded end position must match");
   Require(FloatNear(loaded.m_timeDuration.count(), 2.5f), "Loaded move duration must match");
   Require(FloatNear(loaded.m_pauseDuration.count(), 1.25f), "Loaded pause duration must match");
   Require(loaded.m_rotationMode == AnimationPoint::RotationMode::Absolute,
           "Loaded rotation mode must be ABSOLUTE");
   Require(FloatNear(loaded.m_rotation, -135.0f), "Loaded rotation angle must match");
   Require(FloatNear(loaded.m_rotationDuration.count(), 0.75f),
           "Loaded rotation duration must match");

   // Relative mode round-trip
   const AnimationPoint relOrig(71, {10.0f, 20.0f}, time::seconds(1.0f), time::seconds(0.0f),
                                AnimationPoint::RotationMode::Relative, 90.0f, time::seconds(0.5f));
   const auto relLoaded = ReadAnimationPoint(WriteAnimationPoint(relOrig), 71);
   Require(relLoaded.m_rotationMode == AnimationPoint::RotationMode::Relative,
           "Relative mode must round-trip cleanly");

   // Legacy JSON backward compatibility (only end position & time duration)
   const nlohmann::json legacy = {
      {"end position", {320.0f, 640.0f}},
      {"time duration", 3.0f},
   };
   const auto legacyLoaded = ReadAnimationPoint(legacy, 72);
   Require(VecNear(legacyLoaded.m_end, {320.0f, 640.0f}, 1e-4f), "Legacy end position must load");
   Require(FloatNear(legacyLoaded.m_timeDuration.count(), 3.0f), "Legacy duration must load");
   Require(FloatNear(legacyLoaded.m_pauseDuration.count(), 0.0f),
           "Legacy pause duration must default to 0");
   Require(legacyLoaded.m_rotationMode == AnimationPoint::RotationMode::None,
           "Legacy rotation mode must default to NONE");
   Require(FloatNear(legacyLoaded.m_rotation, 0.0f), "Legacy rotation must default to 0");
   Require(FloatNear(legacyLoaded.m_rotationDuration.count(), 0.0f),
           "Legacy rotation duration must default to 0");

   // Negative durations & unknown mode must sanitize safely
   const nlohmann::json invalid = {
      {"end position", {1.0f, 2.0f}},
      {"time duration", -5.0f},
      {"pause duration", -2.0f},
      {"rotation mode", "InvalidMode"},
      {"rotation", 45.0f},
      {"rotation duration", -1.0f},
   };
   const auto sanitized = ReadAnimationPoint(invalid, 73);
   Require(FloatNear(sanitized.m_timeDuration.count(), 0.0f), "Negative time must clamp to 0");
   Require(FloatNear(sanitized.m_pauseDuration.count(), 0.0f), "Negative pause must clamp to 0");
   Require(sanitized.m_rotationMode == AnimationPoint::RotationMode::None,
           "Unknown rotation mode must fallback to NONE");
   Require(FloatNear(sanitized.m_rotationDuration.count(), 0.0f),
           "Negative rotation duration must clamp to 0");
}

void
TestStartAnimationPoint()
{
   // 1. Start point ONLY (no waypoints) with pause + Absolute rotation
   Animatable stationary(Animatable::ANIMATION_TYPE::LOOP);
   const glm::vec2 origin = {40.0f, 80.0f};
   stationary.SetAnimationStartLocation(origin);
   stationary.SetAnimationStartRotation(0.0f);
   Require(!stationary.HasStartPointAnimation(),
           "Default start point must not count as active animation");
   Require(!stationary.HasAnimation(), "Empty animatable with default start point has no animation");

   const AnimationPoint startCfg(80, {999.0f, 999.0f}, time::seconds(5.0f), time::seconds(1.0f),
                                 AnimationPoint::RotationMode::Absolute, 90.0f,
                                 time::seconds(1.0f));
   stationary.SetStartAnimationPoint(startCfg);
   Require(stationary.HasStartPointAnimation() && stationary.HasAnimation(),
           "Configured start point must activate HasAnimation()");
   Require(VecNear(stationary.GetStartAnimationPoint().m_end, origin, 1e-4f),
           "Start point position must remain synced to animationStartPosition");
   Require(FloatNear(stationary.GetStartAnimationPoint().m_timeDuration.count(), 0.0f),
           "Start point move duration must be clamped to 0");
   Require(FloatNear(stationary.GetAnimationDuration().count(), 2.0f),
           "Start-only duration must be pause(1s) + rotate(1s) = 2s");

   // At 0.5s: PAUSED at origin facing 0 deg
   const auto atPause = stationary.SetAnimation(time::milliseconds(500.0f));
   Require(VecNear(atPause, {0.0f, 0.0f}), "Start-only pause must have zero offset");
   Require(stationary.GetAnimationPhase() == Animatable::AnimationPhase::PAUSED,
           "Phase at 0.5s must be PAUSED");
   Require(stationary.GetAnimationRotation().has_value()
              && AngleNear(*stationary.GetAnimationRotation(), 0.0f),
           "Heading during start pause must hold initial rotation");

   // At 1.5s: ROTATING halfway from 0 to 90 deg -> 45 deg
   (void)stationary.SetAnimation(time::milliseconds(1500.0f));
   Require(stationary.GetAnimationPhase() == Animatable::AnimationPhase::ROTATING,
           "Phase at 1.5s must be ROTATING");
   Require(stationary.GetAnimationRotation().has_value()
              && AngleNear(*stationary.GetAnimationRotation(), glm::radians(45.0f)),
           "Heading halfway through start rotation must be 45 deg");

   // 2. Start point + waypoint in REVERSABLE mode
   Animatable patrol(Animatable::ANIMATION_TYPE::REVERSABLE);
   const glm::vec2 startPos = {0.0f, 0.0f};
   const glm::vec2 pt1 = {100.0f, 0.0f};
   patrol.SetAnimationStartLocation(startPos);
   patrol.SetAnimationStartRotation(glm::radians(180.0f));
   patrol.SetStartAnimationPoint(AnimationPoint(81, startPos, time::seconds(0.0f),
                                                time::seconds(1.0f),
                                                AnimationPoint::RotationMode::Relative, -90.0f,
                                                time::seconds(0.5f)));
   patrol.SetAnimationKeypoints({
      AnimationPoint(81, pt1, time::seconds(2.0f), time::seconds(0.5f),
                     AnimationPoint::RotationMode::None, 0.0f, time::seconds(0.0f)),
   });

   // Start(1.0 + 0.5) + Forward(2.0 + 0.5) + Reverse(2.0) = 6.0s
   Require(FloatNear(patrol.GetAnimationDuration().count(), 6.0f),
           "Reversable duration with start point must be 6.0s");

   // Scrub during start pause (0.5s) -> still at startPos facing 180 deg
   Require(VecNear(patrol.SetAnimation(time::milliseconds(500.0f)), {0.0f, 0.0f}),
           "Start pause must hold at origin");
   Require(patrol.GetAnimationPhase() == Animatable::AnimationPhase::PAUSED,
           "Must be PAUSED during start pause");
   Require(patrol.GetAnimationRotation().has_value()
              && AngleNear(*patrol.GetAnimationRotation(), glm::radians(180.0f)),
           "Start pause must hold start heading");

   // Scrub during start rotation (1.25s = halfway through -90 deg from 180 -> 135 deg)
   (void)patrol.SetAnimation(time::milliseconds(1250.0f));
   Require(patrol.GetAnimationPhase() == Animatable::AnimationPhase::ROTATING,
           "Must be ROTATING during start rotation");
   Require(patrol.GetAnimationRotation().has_value()
              && AngleNear(*patrol.GetAnimationRotation(), glm::radians(135.0f)),
           "Start relative rotation must interpolate from start heading");

   // Scrub halfway through forward move (2.5s = 1.0s into 2.0s move) -> (50, 0)
   const auto midForward = patrol.SetAnimation(time::milliseconds(2500.0f));
   Require(VecNear(midForward, {50.0f, 0.0f}), "Forward move must begin after start pause+rotate");
   Require(patrol.GetAnimationPhase() == Animatable::AnimationPhase::MOVING,
           "Must be MOVING at 2.5s");

   // Playback 2 full cycles (12s at 20ms/frame = 600 frames) with zero drift
   patrol.ResetAnimation();
   glm::vec2 pos = startPos;
   int cycles = 0;
   for (int frame = 0; frame < 600; ++frame)
   {
      pos += patrol.Animate(time::milliseconds(20.0f));
      if (patrol.AnimationFinished())
      {
         ++cycles;
         Require(VecNear(pos, startPos, 0.5f),
                 "Patrol with modifiable start point must return accurately to start");
      }
   }
   Require(cycles == 2, "12s playback of 6s patrol must complete 2 cycles");

   // Resetting start point back to None/0s disables start point animation
   stationary.SetStartAnimationPoint(AnimationPoint(80));
   Require(!stationary.HasStartPointAnimation() && !stationary.HasAnimation(),
           "Clearing start point options must disable start animation");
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
      TestPauseThenRelativeRotation();
      TestAbsoluteRotationShortestPathAndInstantSnap();
      TestReversablePauseAndRotationAndTimeReversal();
      TestAnimationPointJsonSerialization();
      TestStartAnimationPoint();
      std::cout << "All path animation tests passed!\n";
      return EXIT_SUCCESS;
   }
   catch (const std::exception& ex)
   {
      std::cerr << "path_animation_tests failed: " << ex.what() << '\n';
      return EXIT_FAILURE;
   }
}
