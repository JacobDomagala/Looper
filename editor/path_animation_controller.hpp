#pragma once

#include "object.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace looper {

struct PathAnimationPreviewState
{
   float initialRotation = 0.0f;
   bool active = false;
};

class PathAnimationController
{
 public:
   void
   SetGlobalPreview(bool enabled)
   {
      globalPreview_ = enabled;
      if (!enabled)
      {
         for (auto& entry : previews_)
         {
            entry.second.active = false;
         }
      }
   }

   [[nodiscard]] bool
   IsGlobalPreviewEnabled() const
   {
      return globalPreview_;
   }

   void
   StartObject(Object::ID objectID, float currentRotation)
   {
      EnsureEntry(objectID, currentRotation).active = true;
   }

   void
   PauseObject(Object::ID objectID)
   {
      if (const auto it = previews_.find(objectID); it != previews_.end())
      {
         it->second.active = false;
      }
      SyncGlobalPreviewFlag();
   }

   // Returns true if the object is now active (playing), false if paused.
   bool
   ToggleObject(Object::ID objectID, float currentRotation)
   {
      if (IsActive(objectID))
      {
         PauseObject(objectID);
         return false;
      }

      StartObject(objectID, currentRotation);
      return true;
   }

   void
   TrackForScrub(Object::ID objectID, float currentRotation)
   {
      (void)EnsureEntry(objectID, currentRotation);
   }

   void
   UpdateInitialRotation(Object::ID objectID, float newRotation)
   {
      if (const auto it = previews_.find(objectID); it != previews_.end())
      {
         it->second.initialRotation = newRotation;
         it->second.active = false;
      }
      SyncGlobalPreviewFlag();
   }

   [[nodiscard]] std::optional< float >
   TakeResetRotation(Object::ID objectID)
   {
      const auto it = previews_.find(objectID);
      if (it == previews_.end())
      {
         return std::nullopt;
      }

      const float initialRotation = it->second.initialRotation;
      previews_.erase(it);
      SyncGlobalPreviewFlag();
      return initialRotation;
   }

   void
   Remove(Object::ID objectID)
   {
      previews_.erase(objectID);
      SyncGlobalPreviewFlag();
   }

   void
   Clear()
   {
      previews_.clear();
      globalPreview_ = false;
   }

   [[nodiscard]] bool
   IsActive(Object::ID objectID) const
   {
      const auto it = previews_.find(objectID);
      return it != previews_.end() && it->second.active;
   }

   [[nodiscard]] std::optional< float >
   InitialRotation(Object::ID objectID) const
   {
      if (const auto it = previews_.find(objectID); it != previews_.end())
      {
         return it->second.initialRotation;
      }
      return std::nullopt;
   }

   [[nodiscard]] bool
   IsTracked(Object::ID objectID) const
   {
      return previews_.contains(objectID);
   }

   [[nodiscard]] bool
   HasActiveAnimations() const
   {
      return std::ranges::any_of(previews_, [](const auto& entry) { return entry.second.active; });
   }

   [[nodiscard]] size_t
   GetActiveCount() const
   {
      return static_cast< size_t >(std::ranges::count_if(
         previews_, [](const auto& entry) { return entry.second.active; }));
   }

   [[nodiscard]] std::vector< std::pair< Object::ID, float > >
   TakeAllForReset()
   {
      std::vector< std::pair< Object::ID, float > > result;
      result.reserve(previews_.size());
      for (const auto& [id, state] : previews_)
      {
         result.emplace_back(id, state.initialRotation);
      }
      previews_.clear();
      globalPreview_ = false;
      return result;
   }

 private:
   PathAnimationPreviewState&
   EnsureEntry(Object::ID objectID, float currentRotation)
   {
      const auto it = previews_
                         .try_emplace(objectID,
                                      PathAnimationPreviewState{
                                         .initialRotation = currentRotation,
                                         .active = false,
                                      })
                         .first;
      return it->second;
   }

   void
   SyncGlobalPreviewFlag()
   {
      if (!HasActiveAnimations())
      {
         globalPreview_ = false;
      }
   }

   bool globalPreview_ = false;
   std::unordered_map< Object::ID, PathAnimationPreviewState > previews_;
};

} // namespace looper
