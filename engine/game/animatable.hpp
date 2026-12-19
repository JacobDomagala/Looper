#pragma once

#include "object.hpp"
#include "state_list.hpp"
#include "utils/time/timer.hpp"

#include <cstdint>
#include <glm/glm.hpp>
#include <nlohmann/json.hpp>
#include <optional>
#include <string_view>
#include <vector>

namespace looper {

struct AnimationPoint : public Object
{
   enum class RotationMode : std::uint8_t
   {
      None,
      Relative,
      Absolute
   };

   explicit AnimationPoint(ID parentID) : Object(ObjectType::ANIMATION_POINT), m_parent(parentID)
   {
   }

   AnimationPoint(ID parentID, const glm::vec2& endPosition, time::seconds timeDuration,
                  time::seconds pauseDuration = time::seconds(0),
                  RotationMode rotationMode = RotationMode::None, float rotation = 0.0f,
                  time::seconds rotationDuration = time::seconds(0))
      : Object(ObjectType::ANIMATION_POINT),
        m_parent(parentID),
        m_timeDuration(timeDuration),
        m_pauseDuration(pauseDuration),
        m_end(endPosition),
        m_rotationMode(rotationMode),
        m_rotation(rotation),
        m_rotationDuration(rotationDuration)
   {
   }

   [[nodiscard]] static std::string_view
   RotationModeToString(RotationMode mode);

   [[nodiscard]] static RotationMode
   RotationModeFromString(std::string_view value);

   ID m_parent = INVALID_ID;

   // duration of movement throughout this animation section
   time::seconds m_timeDuration = time::seconds(0);

   // duration of pause after reaching endpoint of this animation section
   time::seconds m_pauseDuration = time::seconds(0);

   glm::vec2 m_end = glm::vec2(0.0f, 0.0f);

   // how rotation is applied after pausing at the endpoint
   RotationMode m_rotationMode = RotationMode::None;

   // rotation value in degrees (delta for Relative, world angle for Absolute)
   float m_rotation = 0.0f;

   // duration over which rotation interpolates after pausing (0 = instant snap)
   time::seconds m_rotationDuration = time::seconds(0);
};

[[nodiscard]] AnimationPoint
ReadAnimationPoint(const nlohmann::json& json, Object::ID parentID);

[[nodiscard]] nlohmann::json
WriteAnimationPoint(const AnimationPoint& point);

class Animatable
{
 public:
   enum class ANIMATION_TYPE : std::uint8_t
   {
      LOOP,
      REVERSABLE
   };

   enum class AnimationPhase : std::uint8_t
   {
      MOVING,
      PAUSED,
      ROTATING
   };

   Animatable() = default;
   explicit Animatable(ANIMATION_TYPE type);

   void
   SetAnimationType(ANIMATION_TYPE type);

   [[nodiscard]] ANIMATION_TYPE
   GetAnimationType() const;

   glm::vec2
   SetAnimation(time::milliseconds updateTime);

   // Perform looped animation
   // Returns animate distance
   glm::vec2
   Animate(time::milliseconds updateTime);

   // Perform single animation route
   // Returns animate distance or empty when animation is finished
   glm::vec2
   SingleAnimate(time::milliseconds updateTime);

   [[nodiscard]] bool
   AnimationFinished() const;

   [[nodiscard]] AnimationPhase
   GetAnimationPhase() const;

   // Returns the current world heading in radians (normalized to [-pi, pi]) when defined
   [[nodiscard]] std::optional< float >
   GetAnimationRotation() const;

   AnimationPoint
   CreateAnimationNode(Object::ID parentID, const glm::vec2& position = glm::vec2{});

   void
   AddAnimationNode(const AnimationPoint& newAnimationPoint);

   void
   UpdateAnimationNode(const AnimationPoint& updatedAnimationPoint);

   void
   DeleteAnimationNode(Object::ID animationID);

   void
   SetAnimationKeypoints(std::vector< AnimationPoint >&& keypoints);

   std::vector< AnimationPoint >&
   GetAnimationKeypoints();

   [[nodiscard]] const std::vector< AnimationPoint >&
   GetAnimationKeypoints() const;

   AnimationPoint&
   GetStartAnimationPoint();

   [[nodiscard]] const AnimationPoint&
   GetStartAnimationPoint() const;

   void
   SetStartAnimationPoint(const AnimationPoint& point);

   [[nodiscard]] bool
   HasStartPointAnimation() const;

   [[nodiscard]] bool
   HasAnimation() const;

   [[nodiscard]] time::seconds
   GetAnimationDuration() const;

   void
   RenderAnimationSteps(bool choice);

   [[nodiscard]] bool
   GetRenderAnimationSteps() const;

   void
   LockAnimationSteps(bool lock);

   [[nodiscard]] bool
   GetLockAnimationSteps() const;

   void
   SetAnimationStartLocation(const glm::vec2& position);

   [[nodiscard]] glm::vec2
   GetAnimationStartLocation() const;

   // World heading in radians at the start of the animation (used as fallback before first move)
   void
   SetAnimationStartRotation(float radians);

   [[nodiscard]] std::optional< float >
   GetAnimationStartRotation() const;

   [[nodiscard]] time::milliseconds
   GetTotalTimeElapsed() const;

   void
   UpdateAnimation(bool isReverse);

   void
   ResetAnimation();

   void
   UpdateAnimationData();

 protected:
   void
   UpdateNodes();

   struct State
   {
      glm::vec2 currentAnimationPosition_ = {};
      AnimationPhase currentPhase_ = AnimationPhase::MOVING;
      float currentRotation_ = 0.0f;
      bool hasCurrentRotation_ = false;
      bool animationFinished_ = false;

      // time from Animation start
      time::milliseconds totalTimeElapsed_ = time::milliseconds(0);
   };

   StateList< State > animatableStatesQueue_;
   State animatableCurrentState_;

   std::vector< AnimationPoint > animationPoints_;
   AnimationPoint startAnimationPoint_{Object::INVALID_ID};
   ANIMATION_TYPE type_ = ANIMATION_TYPE::LOOP;
   glm::vec2 animationStartPosition_ = {};
   std::optional< float > animationStartRotation_ = std::nullopt;

   bool renderAnimationSteps_ = false;
   bool lockAnimationSteps_ = false;

 private:
   struct TimelineSegment
   {
      glm::vec2 begin = {};
      glm::vec2 end = {};
      float moveDurationMs = 0.0f;
      float pauseDurationMs = 0.0f;
      AnimationPoint::RotationMode rotationMode = AnimationPoint::RotationMode::None;
      float rotationDegrees = 0.0f;
      float rotationDurationMs = 0.0f;
   };

   struct TimelineSample
   {
      glm::vec2 position = {};
      std::optional< float > rotation = std::nullopt;
      AnimationPhase phase = AnimationPhase::MOVING;
   };

   [[nodiscard]] size_t
   GetTimelineSegmentCount() const;

   [[nodiscard]] TimelineSegment
   GetTimelineSegment(size_t index) const;

   [[nodiscard]] float
   GetTotalDurationMs() const;

   [[nodiscard]] TimelineSample
   EvaluateTimeline(float timeMs) const;
};

} // namespace looper
