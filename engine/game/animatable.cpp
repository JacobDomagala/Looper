#include "animatable.hpp"
#include "common.hpp"
#include "logger.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

namespace looper {

namespace {

constexpr float kDirectionEpsilon = 1e-4f;
constexpr float kEndTimeEpsilonMs = 1e-3f;

[[nodiscard]] float
NormalizeAngle(float radians)
{
   return std::remainder(radians, 2.0f * std::numbers::pi_v< float >);
}

[[nodiscard]] float
ReadJsonFloat(const nlohmann::json& json, const char* key, float fallback)
{
   if (const auto it = json.find(key); it != json.end() && it->is_number())
   {
      const auto value = it->get< float >();
      return std::isfinite(value) ? value : fallback;
   }
   return fallback;
}

[[nodiscard]] float
ToNonNegativeMs(time::seconds duration)
{
   return std::max(0.0f, time::Timer::ConvertToMs(duration).count());
}

} // namespace

std::string_view
AnimationPoint::RotationModeToString(RotationMode mode)
{
   switch (mode)
   {
      case RotationMode::Relative:
         return "Relative";
      case RotationMode::Absolute:
         return "Absolute";
      case RotationMode::None:
      default:
         return "None";
   }
}

AnimationPoint::RotationMode
AnimationPoint::RotationModeFromString(std::string_view value)
{
   if (value == "Relative" || value == "relative")
   {
      return RotationMode::Relative;
   }
   if (value == "Absolute" || value == "absolute")
   {
      return RotationMode::Absolute;
   }
   return RotationMode::None;
}

AnimationPoint
ReadAnimationPoint(const nlohmann::json& json, Object::ID parentID)
{
   AnimationPoint point(parentID);
   if (!json.is_object())
   {
      return point;
   }

   if (const auto endIt = json.find("end position");
       endIt != json.end() && endIt->is_array() && endIt->size() >= 2U && endIt->at(0).is_number()
       && endIt->at(1).is_number())
   {
      point.m_end = glm::vec2(endIt->at(0).get< float >(), endIt->at(1).get< float >());
   }

   point.m_timeDuration = time::seconds(std::max(0.0f, ReadJsonFloat(json, "time duration", 0.0f)));
   point.m_pauseDuration =
      time::seconds(std::max(0.0f, ReadJsonFloat(json, "pause duration", 0.0f)));

   if (const auto modeIt = json.find("rotation mode"); modeIt != json.end() && modeIt->is_string())
   {
      point.m_rotationMode =
         AnimationPoint::RotationModeFromString(modeIt->get< std::string >());
   }

   point.m_rotation = ReadJsonFloat(json, "rotation", 0.0f);
   point.m_rotationDuration =
      time::seconds(std::max(0.0f, ReadJsonFloat(json, "rotation duration", 0.0f)));

   return point;
}

nlohmann::json
WriteAnimationPoint(const AnimationPoint& point)
{
   return {
      {"end position", nlohmann::json{point.m_end.x, point.m_end.y}},
      {"time duration", std::max(0.0f, point.m_timeDuration.count())},
      {"pause duration", std::max(0.0f, point.m_pauseDuration.count())},
      {"rotation mode", std::string(AnimationPoint::RotationModeToString(point.m_rotationMode))},
      {"rotation", point.m_rotation},
      {"rotation duration", std::max(0.0f, point.m_rotationDuration.count())},
   };
}

Animatable::Animatable(ANIMATION_TYPE type) : type_(type)
{
   ResetAnimation();
}

void
Animatable::SetAnimationType(ANIMATION_TYPE type)
{
   type_ = type;
}

Animatable::ANIMATION_TYPE
Animatable::GetAnimationType() const
{
   return type_;
}

size_t
Animatable::GetTimelineSegmentCount() const
{
   if (!HasAnimation())
   {
      return 0U;
   }

   const size_t startOffset = HasStartPointAnimation() ? 1U : 0U;
   const size_t waypointSegments =
      type_ == ANIMATION_TYPE::REVERSABLE ? animationPoints_.size() * 2U : animationPoints_.size();
   return startOffset + waypointSegments;
}

Animatable::TimelineSegment
Animatable::GetTimelineSegment(size_t index) const
{
   const size_t startOffset = HasStartPointAnimation() ? 1U : 0U;
   TimelineSegment segment{};

   if (startOffset > 0U && index == 0U)
   {
      segment.begin = animationStartPosition_;
      segment.end = animationStartPosition_;
      segment.moveDurationMs = 0.0f;
      segment.pauseDurationMs = ToNonNegativeMs(startAnimationPoint_.m_pauseDuration);
      segment.rotationMode = startAnimationPoint_.m_rotationMode;
      segment.rotationDegrees = startAnimationPoint_.m_rotation;
      segment.rotationDurationMs =
         (startAnimationPoint_.m_rotationMode != AnimationPoint::RotationMode::None)
            ? ToNonNegativeMs(startAnimationPoint_.m_rotationDuration)
            : 0.0f;
      return segment;
   }

   const size_t waypointIdx = index - startOffset;
   const size_t count = animationPoints_.size();

   if (waypointIdx < count)
   {
      const auto& point = animationPoints_.at(waypointIdx);
      segment.begin =
         (waypointIdx == 0U) ? animationStartPosition_ : animationPoints_.at(waypointIdx - 1U).m_end;
      segment.end = point.m_end;
      segment.moveDurationMs = ToNonNegativeMs(point.m_timeDuration);
      segment.pauseDurationMs = ToNonNegativeMs(point.m_pauseDuration);
      segment.rotationMode = point.m_rotationMode;
      segment.rotationDegrees = point.m_rotation;
      segment.rotationDurationMs = (point.m_rotationMode != AnimationPoint::RotationMode::None)
                                      ? ToNonNegativeMs(point.m_rotationDuration)
                                      : 0.0f;
      return segment;
   }

   // Reverse pass: traverse waypoints back to animationStartPosition_.
   // Reaching an interior waypoint (i > 0) applies that destination waypoint's pause/rotation.
   const size_t reverseStep = waypointIdx - count;
   const size_t pointIdx = count - 1U - reverseStep;
   const auto& movingPoint = animationPoints_.at(pointIdx);

   segment.begin = movingPoint.m_end;
   segment.moveDurationMs = ToNonNegativeMs(movingPoint.m_timeDuration);

   if (pointIdx > 0U)
   {
      const auto& arrivalPoint = animationPoints_.at(pointIdx - 1U);
      segment.end = arrivalPoint.m_end;
      segment.pauseDurationMs = ToNonNegativeMs(arrivalPoint.m_pauseDuration);
      segment.rotationMode = arrivalPoint.m_rotationMode;
      segment.rotationDegrees = arrivalPoint.m_rotation;
      segment.rotationDurationMs =
         (arrivalPoint.m_rotationMode != AnimationPoint::RotationMode::None)
            ? ToNonNegativeMs(arrivalPoint.m_rotationDuration)
            : 0.0f;
   }
   else
   {
      segment.end = animationStartPosition_;
   }

   return segment;
}

float
Animatable::GetTotalDurationMs() const
{
   float totalMs = 0.0f;
   const size_t segmentCount = GetTimelineSegmentCount();
   for (size_t i = 0U; i < segmentCount; ++i)
   {
      const auto seg = GetTimelineSegment(i);
      totalMs += seg.moveDurationMs + seg.pauseDurationMs + seg.rotationDurationMs;
   }
   return totalMs;
}

Animatable::TimelineSample
Animatable::EvaluateTimeline(float timeMs) const
{
   TimelineSample sample{};
   sample.position = animationStartPosition_;
   sample.rotation = animationStartRotation_;
   if (startAnimationPoint_.m_pauseDuration.count() > 0.0f)
   {
      sample.phase = AnimationPhase::PAUSED;
   }
   else if (startAnimationPoint_.m_rotationMode != AnimationPoint::RotationMode::None
            && startAnimationPoint_.m_rotationDuration.count() > 0.0f)
   {
      sample.phase = AnimationPhase::ROTATING;
   }
   else
   {
      sample.phase = AnimationPhase::MOVING;
   }

   const size_t segmentCount = GetTimelineSegmentCount();
   if (segmentCount == 0U || timeMs <= 0.0f)
   {
      return sample;
   }

   float remaining = timeMs;
   glm::vec2 pos = animationStartPosition_;
   std::optional< float > heading = animationStartRotation_;
   AnimationPhase lastPhase = AnimationPhase::MOVING;

   for (size_t i = 0U; i < segmentCount; ++i)
   {
      const auto seg = GetTimelineSegment(i);
      const glm::vec2 travelVec = seg.end - seg.begin;
      const bool hasMoveHeading = glm::length(travelVec) > kDirectionEpsilon;
      const float moveHeading =
         hasMoveHeading ? NormalizeAngle(glm::atan(travelVec.y, travelVec.x)) : 0.0f;

      // Phase 1: Move along segment
      if (seg.moveDurationMs > 0.0f && remaining < seg.moveDurationMs)
      {
         const float t = remaining / seg.moveDurationMs;
         sample.position = glm::mix(seg.begin, seg.end, t);
         sample.rotation = hasMoveHeading ? std::optional< float >(moveHeading) : heading;
         sample.phase = AnimationPhase::MOVING;
         return sample;
      }

      remaining -= seg.moveDurationMs;
      pos = seg.end;
      if (hasMoveHeading)
      {
         heading = moveHeading;
      }
      lastPhase = AnimationPhase::MOVING;

      // Phase 2: Pause at waypoint before rotating
      if (seg.pauseDurationMs > 0.0f && remaining < seg.pauseDurationMs)
      {
         sample.position = pos;
         sample.rotation = heading;
         sample.phase = AnimationPhase::PAUSED;
         return sample;
      }

      remaining -= seg.pauseDurationMs;
      if (seg.pauseDurationMs > 0.0f)
      {
         lastPhase = AnimationPhase::PAUSED;
      }

      // Phase 3: Rotate at waypoint before leaving for next segment
      if (seg.rotationMode != AnimationPoint::RotationMode::None)
      {
         const float startHeading = heading.value_or(0.0f);
         const float targetRad = glm::radians(seg.rotationDegrees);
         const float deltaRad = (seg.rotationMode == AnimationPoint::RotationMode::Relative)
                                   ? targetRad
                                   : NormalizeAngle(targetRad - startHeading);

         if (seg.rotationDurationMs > 0.0f && remaining < seg.rotationDurationMs)
         {
            const float t = remaining / seg.rotationDurationMs;
            sample.position = pos;
            sample.rotation = NormalizeAngle(startHeading + (t * deltaRad));
            sample.phase = AnimationPhase::ROTATING;
            return sample;
         }

         remaining -= seg.rotationDurationMs;
         heading = NormalizeAngle(startHeading + deltaRad);
         if (seg.rotationDurationMs > 0.0f)
         {
            lastPhase = AnimationPhase::ROTATING;
         }
      }
   }

   sample.position = pos;
   sample.rotation = heading;
   sample.phase = lastPhase;
   return sample;
}

glm::vec2
Animatable::SetAnimation(time::milliseconds updateTime)
{
   if (!HasAnimation())
   {
      ResetAnimation();
      return {};
   }

   const float totalDurationMs = GetTotalDurationMs();
   if (totalDurationMs <= 0.0f)
   {
      ResetAnimation();
      return {};
   }

   const float clampedMs = std::clamp(updateTime.count(), 0.0f, totalDurationMs);
   const auto sample = EvaluateTimeline(clampedMs);

   animatableCurrentState_.totalTimeElapsed_ = time::milliseconds(clampedMs);
   animatableCurrentState_.currentAnimationPosition_ = sample.position;
   animatableCurrentState_.currentPhase_ = sample.phase;
   animatableCurrentState_.currentRotation_ = sample.rotation.value_or(0.0f);
   animatableCurrentState_.hasCurrentRotation_ = sample.rotation.has_value();
   animatableCurrentState_.animationFinished_ = (clampedMs + kEndTimeEpsilonMs >= totalDurationMs);

   return sample.position - animationStartPosition_;
}

glm::vec2
Animatable::Animate(time::milliseconds updateTime)
{
   if (!HasAnimation())
   {
      return {};
   }

   const float totalDurationMs = GetTotalDurationMs();
   if (totalDurationMs <= 0.0f)
   {
      return {};
   }

   const float dtMs = std::max(0.0f, updateTime.count());
   const glm::vec2 prevPos = animatableCurrentState_.currentAnimationPosition_;
   animatableCurrentState_.animationFinished_ = false;

   const float nextTimeMs = animatableCurrentState_.totalTimeElapsed_.count() + dtMs;
   if (nextTimeMs + kEndTimeEpsilonMs >= totalDurationMs)
   {
      const auto endSample = EvaluateTimeline(totalDurationMs);
      const glm::vec2 delta = endSample.position - prevPos;

      // Reset cycle progress for the next tick while retaining the finishing frame's pose
      animatableCurrentState_.totalTimeElapsed_ = time::milliseconds(0.0f);
      animatableCurrentState_.currentAnimationPosition_ = animationStartPosition_;
      animatableCurrentState_.currentPhase_ = endSample.phase;
      animatableCurrentState_.currentRotation_ = endSample.rotation.value_or(0.0f);
      animatableCurrentState_.hasCurrentRotation_ = endSample.rotation.has_value();
      animatableCurrentState_.animationFinished_ = true;

      return delta;
   }

   const auto sample = EvaluateTimeline(nextTimeMs);
   const glm::vec2 delta = sample.position - prevPos;

   animatableCurrentState_.totalTimeElapsed_ = time::milliseconds(nextTimeMs);
   animatableCurrentState_.currentAnimationPosition_ = sample.position;
   animatableCurrentState_.currentPhase_ = sample.phase;
   animatableCurrentState_.currentRotation_ = sample.rotation.value_or(0.0f);
   animatableCurrentState_.hasCurrentRotation_ = sample.rotation.has_value();

   return delta;
}

glm::vec2
Animatable::SingleAnimate(time::milliseconds updateTime)
{
   if (animatableCurrentState_.animationFinished_)
   {
      animatableCurrentState_.animationFinished_ = false;
      return glm::vec2{};
   }

   return Animate(updateTime);
}

bool
Animatable::AnimationFinished() const
{
   return animatableCurrentState_.animationFinished_;
}

Animatable::AnimationPhase
Animatable::GetAnimationPhase() const
{
   return animatableCurrentState_.currentPhase_;
}

std::optional< float >
Animatable::GetAnimationRotation() const
{
   if (!animatableCurrentState_.hasCurrentRotation_)
   {
      return std::nullopt;
   }
   return animatableCurrentState_.currentRotation_;
}

AnimationPoint
Animatable::CreateAnimationNode(Object::ID parentID, const glm::vec2& position)
{
   const auto nodePosition =
      animationPoints_.empty() ? position : animationPoints_.back().m_end + glm::vec2(20.0f, 20.0f);
   auto newNode = AnimationPoint(parentID, nodePosition, time::seconds(2));
   AddAnimationNode(newNode);

   return newNode;
}

void
Animatable::AddAnimationNode(const AnimationPoint& newAnimationPoint)
{
   animationPoints_.push_back(newAnimationPoint);
   ResetAnimation();
}

void
Animatable::UpdateAnimationNode(const AnimationPoint& updatedAnimationPoint)
{
   auto const updatedPointIt =
      std::ranges::find_if(animationPoints_, [&updatedAnimationPoint](const auto& animationPoint) {
         return animationPoint.GetID() == updatedAnimationPoint.GetID();
      });

   if (updatedPointIt != animationPoints_.end())
   {
      updatedPointIt->m_end = updatedAnimationPoint.m_end;
      updatedPointIt->m_timeDuration = updatedAnimationPoint.m_timeDuration;
      updatedPointIt->m_pauseDuration = updatedAnimationPoint.m_pauseDuration;
      updatedPointIt->m_rotationMode = updatedAnimationPoint.m_rotationMode;
      updatedPointIt->m_rotation = updatedAnimationPoint.m_rotation;
      updatedPointIt->m_rotationDuration = updatedAnimationPoint.m_rotationDuration;
   }

   UpdateNodes();
}

void
Animatable::DeleteAnimationNode(Object::ID animationID)
{
   auto const it = std::ranges::find_if(
      animationPoints_, [animationID](const auto& point) { return point.GetID() == animationID; });

   if (it != animationPoints_.end())
   {
      animationPoints_.erase(it);
      ResetAnimation();
   }
   else
   {
      Logger::Warn("Attempting to remove non existing node with ID={}", animationID);
   }
}

void
Animatable::SetAnimationKeypoints(std::vector< AnimationPoint >&& keypoints)
{
   animationPoints_ = std::move(keypoints);
   ResetAnimation();
}

std::vector< AnimationPoint >&
Animatable::GetAnimationKeypoints()
{
   return animationPoints_;
}

const std::vector< AnimationPoint >&
Animatable::GetAnimationKeypoints() const
{
   return animationPoints_;
}

AnimationPoint&
Animatable::GetStartAnimationPoint()
{
   return startAnimationPoint_;
}

const AnimationPoint&
Animatable::GetStartAnimationPoint() const
{
   return startAnimationPoint_;
}

void
Animatable::SetStartAnimationPoint(const AnimationPoint& point)
{
   if (point.m_parent != Object::INVALID_ID)
   {
      startAnimationPoint_.m_parent = point.m_parent;
   }
   startAnimationPoint_.m_end = animationStartPosition_;
   startAnimationPoint_.m_timeDuration = time::seconds(0);
   startAnimationPoint_.m_pauseDuration = time::seconds(std::max(0.0f, point.m_pauseDuration.count()));
   startAnimationPoint_.m_rotationMode = point.m_rotationMode;
   startAnimationPoint_.m_rotation = point.m_rotation;
   startAnimationPoint_.m_rotationDuration =
      time::seconds(std::max(0.0f, point.m_rotationDuration.count()));
   UpdateAnimationData();
}

bool
Animatable::HasStartPointAnimation() const
{
   return startAnimationPoint_.m_pauseDuration.count() > 0.0f
          || startAnimationPoint_.m_rotationMode != AnimationPoint::RotationMode::None;
}

bool
Animatable::HasAnimation() const
{
   return !animationPoints_.empty() || HasStartPointAnimation();
}

time::seconds
Animatable::GetAnimationDuration() const
{
   return time::seconds(GetTotalDurationMs() / 1000.0f);
}

void
Animatable::UpdateAnimation(bool isReverse)
{
   if (isReverse)
   {
      animatableCurrentState_ = animatableStatesQueue_.GetLastState();
   }
   else
   {
      animatableStatesQueue_.PushState(animatableCurrentState_);
   }
}

void
Animatable::UpdateNodes()
{
}

void
Animatable::ResetAnimation()
{
   animatableCurrentState_.currentAnimationPosition_ = animationStartPosition_;
   if (startAnimationPoint_.m_pauseDuration.count() > 0.0f)
   {
      animatableCurrentState_.currentPhase_ = AnimationPhase::PAUSED;
   }
   else if (startAnimationPoint_.m_rotationMode != AnimationPoint::RotationMode::None
            && startAnimationPoint_.m_rotationDuration.count() > 0.0f)
   {
      animatableCurrentState_.currentPhase_ = AnimationPhase::ROTATING;
   }
   else
   {
      animatableCurrentState_.currentPhase_ = AnimationPhase::MOVING;
   }
   animatableCurrentState_.currentRotation_ = animationStartRotation_.value_or(0.0f);
   animatableCurrentState_.hasCurrentRotation_ = animationStartRotation_.has_value();
   animatableCurrentState_.animationFinished_ = false;
   animatableCurrentState_.totalTimeElapsed_ = time::milliseconds(0);
}

time::milliseconds
Animatable::GetTotalTimeElapsed() const
{
   return animatableCurrentState_.totalTimeElapsed_;
}

void
Animatable::UpdateAnimationData()
{
   if (!HasAnimation())
   {
      ResetAnimation();
      return;
   }

   const float totalDurationMs = GetTotalDurationMs();
   if (totalDurationMs <= 0.0f)
   {
      ResetAnimation();
      return;
   }

   const float clampedMs =
      std::clamp(animatableCurrentState_.totalTimeElapsed_.count(), 0.0f, totalDurationMs);
   const auto sample = EvaluateTimeline(clampedMs);
   animatableCurrentState_.totalTimeElapsed_ = time::milliseconds(clampedMs);
   animatableCurrentState_.currentAnimationPosition_ = sample.position;
   animatableCurrentState_.currentPhase_ = sample.phase;
   animatableCurrentState_.currentRotation_ = sample.rotation.value_or(0.0f);
   animatableCurrentState_.hasCurrentRotation_ = sample.rotation.has_value();
}

void
Animatable::RenderAnimationSteps(bool choice)
{
   renderAnimationSteps_ = choice;
}

bool
Animatable::GetRenderAnimationSteps() const
{
   return renderAnimationSteps_;
}

void
Animatable::LockAnimationSteps(bool lock)
{
   lockAnimationSteps_ = lock;
}

bool
Animatable::GetLockAnimationSteps() const
{
   return lockAnimationSteps_;
}

void
Animatable::SetAnimationStartLocation(const glm::vec2& position)
{
   animationStartPosition_ = position;
   startAnimationPoint_.m_end = position;

   if (animatableCurrentState_.totalTimeElapsed_.count() <= 0.0f)
   {
      animatableCurrentState_.currentAnimationPosition_ = animationStartPosition_;
   }
}

glm::vec2
Animatable::GetAnimationStartLocation() const
{
   return animationStartPosition_;
}

void
Animatable::SetAnimationStartRotation(float radians)
{
   animationStartRotation_ = NormalizeAngle(radians);
   if (animatableCurrentState_.totalTimeElapsed_.count() <= 0.0f)
   {
      animatableCurrentState_.currentRotation_ = *animationStartRotation_;
      animatableCurrentState_.hasCurrentRotation_ = true;
   }
}

std::optional< float >
Animatable::GetAnimationStartRotation() const
{
   return animationStartRotation_;
}

} // namespace looper
