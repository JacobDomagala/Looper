#pragma once

#include "common.hpp"

#include <vector>

namespace looper {

template < typename StateT > struct StateList
{
   [[nodiscard]] int32_t
   GetNumFrames() const
   {
      return numFrames_;
   }

   [[nodiscard]] const StateT&
   PeekLastState() const
   {
      if (frames_.empty())
      {
         static const StateT emptyState{};
         return emptyState;
      }
      const auto lastIdx = (lastIdx_ == 0) ? lastFrame_ : lastIdx_;
      return frames_.at(static_cast< size_t >(lastIdx - 1));
   }

   const StateT&
   GetLastState()
   {
      if (frames_.empty())
      {
         static const StateT emptyState{};
         return emptyState;
      }
      lastIdx_ = (lastIdx_ == 0) ? lastFrame_ : lastIdx_;
      const auto& frame = frames_.at(static_cast< size_t >(lastIdx_ - 1));

      lastIdx_--;
      numFrames_--;
      return frame;
   }

   void
   PushState(const StateT& newState)
   {
      if (frames_.empty())
      {
         frames_.resize(static_cast< size_t >(NUM_FRAMES_TO_SAVE));
      }
      frames_.at(static_cast< size_t >(lastIdx_++)) = newState;
      lastIdx_ = (lastIdx_ == lastFrame_) ? 0 : lastIdx_;
      numFrames_++;
   }

 private:
   std::vector< StateT > frames_;
   int32_t numFrames_ = {};
   int32_t firstIdx_ = {};
   int32_t lastIdx_ = {};
   int32_t lastFrame_ = NUM_FRAMES_TO_SAVE - 1;
};

} // namespace looper
