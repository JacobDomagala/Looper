#pragma once

#include "object.hpp"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <vector>

namespace looper {

struct PickCandidate
{
   Object::ID id = Object::INVALID_ID;
   // Lower render layer index is closer to the camera (0 = topmost, 10 = background).
   int32_t layer = 0;
   // Within the same layer, higher layerIdx is drawn later (visually on top).
   int32_t layerIdx = 0;
};

/**
 * \brief Sort overlapping hit candidates from visually topmost to bottommost:
 * lowest render layer first, then all sprites on that layer from highest layerIdx
 * to lowest before moving to the next lower layer (higher layer number).
 */
[[nodiscard]] inline std::vector< Object::ID >
SortPickCandidates(std::vector< PickCandidate > candidates)
{
   std::ranges::sort(candidates, [](const PickCandidate& lhs, const PickCandidate& rhs) {
      if (lhs.layer != rhs.layer)
      {
         return lhs.layer < rhs.layer;
      }
      if (lhs.layerIdx != rhs.layerIdx)
      {
         return lhs.layerIdx > rhs.layerIdx;
      }
      return lhs.id > rhs.id;
   });

   std::vector< Object::ID > ordered;
   ordered.reserve(candidates.size());
   for (const auto& candidate : candidates)
   {
      if (candidate.id != Object::INVALID_ID
          && std::ranges::find(ordered, candidate.id) == ordered.end())
      {
         ordered.push_back(candidate.id);
      }
   }

   return ordered;
}

/**
 * \brief Pick the next sprite from an ordered topmost-to-bottommost hit stack.
 * - Initial click (or a different stack / multi-select) selects the topmost sprite.
 * - Clicking again on the topmost sprite, or continuing clicks on the same stack,
 *   advances through every sprite on the current layer before stepping to lower layers,
 *   wrapping back to the topmost sprite after the bottommost one.
 */
[[nodiscard]] inline Object::ID
SelectNextPickCandidate(const std::vector< Object::ID >& hits, Object::ID currentSelected,
                        std::vector< Object::ID >& lastClickHits, bool groupSelect)
{
   if (hits.empty())
   {
      lastClickHits.clear();
      return Object::INVALID_ID;
   }

   if (groupSelect)
   {
      lastClickHits.clear();
      return hits.front();
   }

   Object::ID chosen = hits.front();
   if (currentSelected != Object::INVALID_ID)
   {
      if (currentSelected == hits.front())
      {
         chosen = hits.size() > 1U ? hits.at(1U) : hits.front();
      }
      else if (hits == lastClickHits)
      {
         const auto found = std::ranges::find(hits, currentSelected);
         if (found != hits.end())
         {
            const auto currentIndex =
               static_cast< size_t >(std::distance(hits.begin(), found));
            chosen = hits.at((currentIndex + 1U) % hits.size());
         }
      }
   }

   lastClickHits = hits;
   return chosen;
}

} // namespace looper
