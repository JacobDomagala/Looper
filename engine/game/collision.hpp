#pragma once

#include "renderer/types.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <glm/glm.hpp>
#include <vector>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace looper {

inline constexpr uint8_t COLLISION_ALPHA_THRESHOLD = 32U;

class AlphaMask
{
 public:
   AlphaMask() = default;

   static AlphaMask
   FromRgba(const uint8_t* rgbaBytes, uint32_t width, uint32_t height,
            uint8_t alphaThreshold = COLLISION_ALPHA_THRESHOLD)
   {
      AlphaMask mask;
      if (rgbaBytes == nullptr || width == 0U || height == 0U)
      {
         return mask;
      }

      mask.width_ = width;
      mask.height_ = height;
      const size_t pixelCount = static_cast< size_t >(width) * static_cast< size_t >(height);
      mask.bits_.assign((pixelCount + 7U) / 8U, 0U);

      bool anyTransparent = false;
      bool anyOpaque = false;
      for (size_t i = 0; i < pixelCount; ++i)
      {
         if (rgbaBytes[(i * 4U) + 3U] >= alphaThreshold)
         {
            mask.bits_.at(i >> 3U) |= static_cast< uint8_t >(1U << (i & 7U));
            anyOpaque = true;
         }
         else
         {
            anyTransparent = true;
         }
      }

      mask.hasTransparency_ = anyTransparent;
      mask.hasAnyOpaque_ = anyOpaque;
      if (!anyTransparent || !anyOpaque)
      {
         // Fully opaque or fully transparent masks do not need per-pixel bit storage.
         mask.bits_.clear();
         mask.bits_.shrink_to_fit();
      }
      return mask;
   }

   [[nodiscard]] bool
   IsValid() const
   {
      return width_ > 0U && height_ > 0U;
   }

   [[nodiscard]] bool
   HasTransparency() const
   {
      return hasTransparency_;
   }

   [[nodiscard]] bool
   HasAnyOpaque() const
   {
      return !IsValid() || hasAnyOpaque_;
   }

   [[nodiscard]] uint32_t
   GetWidth() const
   {
      return width_;
   }

   [[nodiscard]] uint32_t
   GetHeight() const
   {
      return height_;
   }

   [[nodiscard]] bool
   IsOpaqueAtTexel(uint32_t tx, uint32_t ty) const
   {
      if (!IsValid() || !hasTransparency_)
      {
         return hasAnyOpaque_ || !IsValid();
      }
      if (!hasAnyOpaque_)
      {
         return false;
      }

      const uint32_t x = std::min(tx, width_ - 1U);
      const uint32_t y = std::min(ty, height_ - 1U);
      const size_t idx = (static_cast< size_t >(y) * static_cast< size_t >(width_)) + x;
      return (bits_.at(idx >> 3U) & static_cast< uint8_t >(1U << (idx & 7U))) != 0U;
   }

   [[nodiscard]] bool
   IsOpaqueAtUV(float u, float v) const
   {
      if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f)
      {
         return false;
      }
      if (!IsValid())
      {
         return true;
      }
      if (!hasTransparency_)
      {
         return hasAnyOpaque_;
      }
      if (!hasAnyOpaque_)
      {
         return false;
      }

      const float clampedU = std::clamp(u, 0.0f, 1.0f);
      const float clampedV = std::clamp(v, 0.0f, 1.0f);
      const uint32_t tx = std::min(
         static_cast< uint32_t >(std::floor(clampedU * static_cast< float >(width_))), width_ - 1U);
      const uint32_t ty =
         std::min(static_cast< uint32_t >(std::floor(clampedV * static_cast< float >(height_))),
                  height_ - 1U);
      return IsOpaqueAtTexel(tx, ty);
   }

   [[nodiscard]] bool
   HasOpaqueInUVRect(const glm::vec2& uvMin, const glm::vec2& uvMax) const
   {
      const float u0 = std::clamp(std::min(uvMin.x, uvMax.x), 0.0f, 1.0f);
      const float u1 = std::clamp(std::max(uvMin.x, uvMax.x), 0.0f, 1.0f);
      const float v0 = std::clamp(std::min(uvMin.y, uvMax.y), 0.0f, 1.0f);
      const float v1 = std::clamp(std::max(uvMin.y, uvMax.y), 0.0f, 1.0f);

      if (!IsValid())
      {
         return true;
      }
      if (!hasTransparency_)
      {
         return hasAnyOpaque_;
      }
      if (!hasAnyOpaque_)
      {
         return false;
      }

      const auto widthF = static_cast< float >(width_);
      const auto heightF = static_cast< float >(height_);
      const uint32_t txMin =
         std::min(static_cast< uint32_t >(std::floor(u0 * widthF)), width_ - 1U);
      const uint32_t tyMin =
         std::min(static_cast< uint32_t >(std::floor(v0 * heightF)), height_ - 1U);

      uint32_t txMax = txMin;
      if (u1 > u0)
      {
         const auto ceilX = static_cast< int64_t >(std::ceil(u1 * widthF)) - 1;
         txMax = static_cast< uint32_t >(
            std::clamp< int64_t >(ceilX, static_cast< int64_t >(txMin), width_ - 1U));
      }

      uint32_t tyMax = tyMin;
      if (v1 > v0)
      {
         const auto ceilY = static_cast< int64_t >(std::ceil(v1 * heightF)) - 1;
         tyMax = static_cast< uint32_t >(
            std::clamp< int64_t >(ceilY, static_cast< int64_t >(tyMin), height_ - 1U));
      }

      for (uint32_t ty = tyMin; ty <= tyMax; ++ty)
      {
         const size_t rowOffset = static_cast< size_t >(ty) * static_cast< size_t >(width_);
         for (uint32_t tx = txMin; tx <= txMax; ++tx)
         {
            const size_t idx = rowOffset + tx;
            if ((bits_.at(idx >> 3U) & static_cast< uint8_t >(1U << (idx & 7U))) != 0U)
            {
               return true;
            }
         }
      }

      return false;
   }

 private:
   uint32_t width_ = 0U;
   uint32_t height_ = 0U;
   bool hasTransparency_ = false;
   bool hasAnyOpaque_ = true;
   std::vector< uint8_t > bits_;
};

struct SpriteCollisionShape
{
   glm::vec2 position = {};
   glm::vec2 size = {};
   float angle = 0.0f;
   glm::vec4 uvRect = {0.0f, 0.0f, 1.0f, 1.0f};
   float alpha = 1.0f;
   const AlphaMask* alphaMask = nullptr;

   [[nodiscard]] bool
   IsValid() const
   {
      return size.x > 0.0f && size.y > 0.0f && alpha > 0.001f;
   }

   [[nodiscard]] glm::vec2
   WorldToLocalSpace(const glm::vec2& worldPos) const
   {
      const glm::vec2 delta = worldPos - position;
      const float c = std::cos(-angle);
      const float s = std::sin(-angle);
      return {(delta.x * c) - (delta.y * s), (delta.x * s) + (delta.y * c)};
   }

   [[nodiscard]] glm::vec2
   LocalSpaceToUV(const glm::vec2& localSpace) const
   {
      const float rawU = (localSpace.x / size.x) + 0.5f;
      const float rawV = 0.5f - (localSpace.y / size.y);
      return {
         glm::mix(uvRect.x, uvRect.z, rawU),
         glm::mix(uvRect.y, uvRect.w, rawV),
      };
   }

   [[nodiscard]] bool
   ContainsPoint(const glm::vec2& worldPos) const
   {
      if (!IsValid())
      {
         return false;
      }

      const glm::vec2 local = WorldToLocalSpace(worldPos);
      const glm::vec2 halfSize = size * 0.5f;
      return std::abs(local.x) <= halfSize.x && std::abs(local.y) <= halfSize.y;
   }

   [[nodiscard]] bool
   IsPointOpaque(const glm::vec2& worldPos) const
   {
      if (!IsValid())
      {
         return false;
      }

      const glm::vec2 local = WorldToLocalSpace(worldPos);
      const glm::vec2 halfSize = size * 0.5f;
      if (std::abs(local.x) > halfSize.x || std::abs(local.y) > halfSize.y)
      {
         return false;
      }

      if (alphaMask == nullptr || !alphaMask->HasTransparency())
      {
         return alphaMask == nullptr || alphaMask->HasAnyOpaque();
      }

      const glm::vec2 uv = LocalSpaceToUV(local);
      return alphaMask->IsOpaqueAtUV(uv.x, uv.y);
   }

   [[nodiscard]] std::pair< glm::vec2, glm::vec2 >
   GetWorldAabb() const
   {
      const glm::vec2 halfSize = size * 0.5f;
      const float c = std::abs(std::cos(angle));
      const float s = std::abs(std::sin(angle));
      const glm::vec2 extent = {
         (halfSize.x * c) + (halfSize.y * s),
         (halfSize.x * s) + (halfSize.y * c),
      };
      return {position - extent, position + extent};
   }

   [[nodiscard]] bool
   OverlapsAabb(const glm::vec2& boxMin, const glm::vec2& boxMax) const
   {
      if (!IsValid())
      {
         return false;
      }

      constexpr float eps = 1e-3f;

      // Separating Axis Test on world axes (require positive area overlap so touching edges don't bleed).
      const auto [worldMin, worldMax] = GetWorldAabb();
      if (worldMax.x <= (boxMin.x + eps) || worldMin.x >= (boxMax.x - eps)
          || worldMax.y <= (boxMin.y + eps) || worldMin.y >= (boxMax.y - eps))
      {
         return false;
      }

      // Separating Axis Test on OBB local axes.
      const glm::vec2 boxCenter = (boxMin + boxMax) * 0.5f;
      const glm::vec2 boxHalf = (boxMax - boxMin) * 0.5f;
      const glm::vec2 centerLocal = WorldToLocalSpace(boxCenter);
      const float absCos = std::abs(std::cos(angle));
      const float absSin = std::abs(std::sin(angle));
      const glm::vec2 boxProjHalf = {
         (boxHalf.x * absCos) + (boxHalf.y * absSin),
         (boxHalf.x * absSin) + (boxHalf.y * absCos),
      };
      const glm::vec2 halfSize = size * 0.5f;
      return std::abs(centerLocal.x) < ((halfSize.x + boxProjHalf.x) - eps)
             && std::abs(centerLocal.y) < ((halfSize.y + boxProjHalf.y) - eps);
   }

   [[nodiscard]] bool
   OverlapsAabbOpaque(const glm::vec2& boxMin, const glm::vec2& boxMax) const
   {
      if (!OverlapsAabb(boxMin, boxMax))
      {
         return false;
      }

      if (alphaMask == nullptr || !alphaMask->HasTransparency())
      {
         return alphaMask == nullptr || alphaMask->HasAnyOpaque();
      }
      if (!alphaMask->HasAnyOpaque())
      {
         return false;
      }

      const glm::vec2 halfSize = size * 0.5f;

      // Exact fast path when unrotated (or rotated by a multiple of 90 degrees).
      const float sinA = std::sin(angle);
      const float cosA = std::cos(angle);
      if (std::abs(sinA) < 1e-4f || std::abs(cosA) < 1e-4f)
      {
         const std::array< glm::vec2, 4 > corners = {{
            WorldToLocalSpace({boxMin.x, boxMin.y}),
            WorldToLocalSpace({boxMax.x, boxMin.y}),
            WorldToLocalSpace({boxMax.x, boxMax.y}),
            WorldToLocalSpace({boxMin.x, boxMax.y}),
         }};
         glm::vec2 localMin = corners.at(0);
         glm::vec2 localMax = corners.at(0);
         for (size_t i = 1; i < corners.size(); ++i)
         {
            localMin = glm::min(localMin, corners.at(i));
            localMax = glm::max(localMax, corners.at(i));
         }
         localMin = glm::max(localMin, -halfSize);
         localMax = glm::min(localMax, halfSize);
         if (localMin.x > localMax.x || localMin.y > localMax.y)
         {
            return false;
         }

         const glm::vec2 uvA = LocalSpaceToUV(localMin);
         const glm::vec2 uvB = LocalSpaceToUV(localMax);
         return alphaMask->HasOpaqueInUVRect(uvA, uvB);
      }

      // Rotated sprite with alpha: quick center/corners probe, then dense sub-grid over overlap.
      const glm::vec2 boxCenter = (boxMin + boxMax) * 0.5f;
      if (IsPointOpaque(boxCenter))
      {
         return true;
      }

      const auto [worldMin, worldMax] = GetWorldAabb();
      const glm::vec2 overlapMin = glm::max(boxMin, worldMin);
      const glm::vec2 overlapMax = glm::min(boxMax, worldMax);
      const glm::vec2 overlapSize = overlapMax - overlapMin;
      if (overlapSize.x < 0.0f || overlapSize.y < 0.0f)
      {
         return false;
      }

      const float uvSpanX = std::max(std::abs(uvRect.z - uvRect.x), 1e-4f);
      const float uvSpanY = std::max(std::abs(uvRect.w - uvRect.y), 1e-4f);
      const float texelWorldX = size.x / (static_cast< float >(alphaMask->GetWidth()) * uvSpanX);
      const float texelWorldY = size.y / (static_cast< float >(alphaMask->GetHeight()) * uvSpanY);
      const float minTexelWorld = std::max(std::min(texelWorldX, texelWorldY), 1.0f);

      const uint32_t stepsX = std::clamp(
         static_cast< uint32_t >(std::ceil(overlapSize.x / minTexelWorld)), 4U, 16U);
      const uint32_t stepsY = std::clamp(
         static_cast< uint32_t >(std::ceil(overlapSize.y / minTexelWorld)), 4U, 16U);

      for (uint32_t sy = 0; sy < stepsY; ++sy)
      {
         const float ty = (static_cast< float >(sy) + 0.5f) / static_cast< float >(stepsY);
         const float wy = glm::mix(overlapMin.y, overlapMax.y, ty);
         for (uint32_t sx = 0; sx < stepsX; ++sx)
         {
            const float tx = (static_cast< float >(sx) + 0.5f) / static_cast< float >(stepsX);
            const float wx = glm::mix(overlapMin.x, overlapMax.x, tx);
            if (IsPointOpaque({wx, wy}))
            {
               return true;
            }
         }
      }

      return false;
   }

   [[nodiscard]] bool
   OverlapsCircleOpaque(const glm::vec2& center, float radius) const
   {
      if (!IsValid())
      {
         return false;
      }
      if (radius <= 0.0f)
      {
         return IsPointOpaque(center);
      }

      // Exact analytical circle-vs-OBB distance test in sprite-local space.
      const glm::vec2 localCenter = WorldToLocalSpace(center);
      const glm::vec2 halfSize = size * 0.5f;
      const glm::vec2 closest = glm::clamp(localCenter, -halfSize, halfSize);
      const glm::vec2 diff = localCenter - closest;
      const float radiusSq = radius * radius;
      if (glm::dot(diff, diff) > radiusSq)
      {
         return false;
      }

      if (alphaMask == nullptr || !alphaMask->HasTransparency())
      {
         return alphaMask == nullptr || alphaMask->HasAnyOpaque();
      }
      if (!alphaMask->HasAnyOpaque())
      {
         return false;
      }

      // Quick center / closest-point hit.
      const glm::vec2 closestUV = LocalSpaceToUV(closest);
      if (alphaMask->IsOpaqueAtUV(closestUV.x, closestUV.y))
      {
         return true;
      }

      // Check texels inside the intersection of the circle and the sprite's local bounds.
      const glm::vec2 localMin = glm::max(localCenter - glm::vec2(radius), -halfSize);
      const glm::vec2 localMax = glm::min(localCenter + glm::vec2(radius), halfSize);
      const glm::vec2 span = localMax - localMin;
      if (span.x < 0.0f || span.y < 0.0f)
      {
         return false;
      }

      const float uvSpanX = std::max(std::abs(uvRect.z - uvRect.x), 1e-4f);
      const float uvSpanY = std::max(std::abs(uvRect.w - uvRect.y), 1e-4f);
      const float texelWorldX = size.x / (static_cast< float >(alphaMask->GetWidth()) * uvSpanX);
      const float texelWorldY = size.y / (static_cast< float >(alphaMask->GetHeight()) * uvSpanY);
      const float stepWorld = std::max(std::min(texelWorldX, texelWorldY), 1.0f);

      const uint32_t stepsX =
         std::clamp(static_cast< uint32_t >(std::ceil(span.x / stepWorld)), 3U, 16U);
      const uint32_t stepsY =
         std::clamp(static_cast< uint32_t >(std::ceil(span.y / stepWorld)), 3U, 16U);

      for (uint32_t sy = 0; sy < stepsY; ++sy)
      {
         const float ty = (static_cast< float >(sy) + 0.5f) / static_cast< float >(stepsY);
         const float ly = glm::mix(localMin.y, localMax.y, ty);
         const float dy = ly - localCenter.y;
         for (uint32_t sx = 0; sx < stepsX; ++sx)
         {
            const float tx = (static_cast< float >(sx) + 0.5f) / static_cast< float >(stepsX);
            const float lx = glm::mix(localMin.x, localMax.x, tx);
            const float dx = lx - localCenter.x;
            if (((dx * dx) + (dy * dy)) > radiusSq)
            {
               continue;
            }
            const glm::vec2 uv = LocalSpaceToUV({lx, ly});
            if (alphaMask->IsOpaqueAtUV(uv.x, uv.y))
            {
               return true;
            }
         }
      }

      return false;
   }
};

struct RasterizedTileSet
{
   std::vector< Tile > boundingTiles;
   std::vector< Tile > solidTiles;
};

[[nodiscard]] inline bool
DoShapesOverlapObb(const SpriteCollisionShape& a, const SpriteCollisionShape& b)
{
   if (!a.IsValid() || !b.IsValid())
   {
      return false;
   }

   constexpr float eps = 1e-3f;
   const auto [minA, maxA] = a.GetWorldAabb();
   const auto [minB, maxB] = b.GetWorldAabb();
   if (maxA.x <= (minB.x + eps) || minA.x >= (maxB.x - eps) || maxA.y <= (minB.y + eps)
       || minA.y >= (maxB.y - eps))
   {
      return false;
   }

   const auto testAxesOf = [](const SpriteCollisionShape& ref, const SpriteCollisionShape& other) {
      const glm::vec2 halfRef = ref.size * 0.5f;
      const glm::vec2 halfOther = other.size * 0.5f;
      const glm::vec2 centerLocal = ref.WorldToLocalSpace(other.position);
      const float relAngle = other.angle - ref.angle;
      const float absCos = std::abs(std::cos(relAngle));
      const float absSin = std::abs(std::sin(relAngle));
      const glm::vec2 projHalf = {
         (halfOther.x * absCos) + (halfOther.y * absSin),
         (halfOther.x * absSin) + (halfOther.y * absCos),
      };
      return std::abs(centerLocal.x) < ((halfRef.x + projHalf.x) - eps)
             && std::abs(centerLocal.y) < ((halfRef.y + projHalf.y) - eps);
   };

   return testAxesOf(a, b) && testAxesOf(b, a);
}

[[nodiscard]] inline bool
DoShapesOverlapOpaque(const SpriteCollisionShape& a, const SpriteCollisionShape& b)
{
   if (!DoShapesOverlapObb(a, b))
   {
      return false;
   }

   const bool aHasAlpha = a.alphaMask != nullptr && a.alphaMask->HasTransparency();
   const bool bHasAlpha = b.alphaMask != nullptr && b.alphaMask->HasTransparency();
   const bool aAnyOpaque = a.alphaMask == nullptr || a.alphaMask->HasAnyOpaque();
   const bool bAnyOpaque = b.alphaMask == nullptr || b.alphaMask->HasAnyOpaque();
   if (!aAnyOpaque || !bAnyOpaque)
   {
      return false;
   }
   if (!aHasAlpha && !bHasAlpha)
   {
      return true;
   }

   const auto [minA, maxA] = a.GetWorldAabb();
   const auto [minB, maxB] = b.GetWorldAabb();
   const glm::vec2 overlapMin = glm::max(minA, minB);
   const glm::vec2 overlapMax = glm::min(maxA, maxB);
   const glm::vec2 overlapSize = overlapMax - overlapMin;
   if (overlapSize.x <= 1e-4f || overlapSize.y <= 1e-4f)
   {
      return false;
   }

   const auto texelWorldSize = [](const SpriteCollisionShape& shape) {
      if (shape.alphaMask == nullptr || !shape.alphaMask->IsValid())
      {
         return 2.0f;
      }
      const float uvSpanX = std::max(std::abs(shape.uvRect.z - shape.uvRect.x), 1e-4f);
      const float uvSpanY = std::max(std::abs(shape.uvRect.w - shape.uvRect.y), 1e-4f);
      const float tx =
         shape.size.x / (static_cast< float >(shape.alphaMask->GetWidth()) * uvSpanX);
      const float ty =
         shape.size.y / (static_cast< float >(shape.alphaMask->GetHeight()) * uvSpanY);
      return std::min(tx, ty);
   };

   const float desiredStep = std::max(std::min(texelWorldSize(a), texelWorldSize(b)), 1.0f);
   const uint32_t stepsX =
      std::clamp(static_cast< uint32_t >(std::ceil(overlapSize.x / desiredStep)), 1U, 64U);
   const uint32_t stepsY =
      std::clamp(static_cast< uint32_t >(std::ceil(overlapSize.y / desiredStep)), 1U, 64U);

   const float dx = overlapSize.x / static_cast< float >(stepsX);
   const float dy = overlapSize.y / static_cast< float >(stepsY);
   const glm::vec2 startWorld = {overlapMin.x + (dx * 0.5f), overlapMin.y + (dy * 0.5f)};

   const float cosA = std::cos(-a.angle);
   const float sinA = std::sin(-a.angle);
   const float cosB = std::cos(-b.angle);
   const float sinB = std::sin(-b.angle);

   const glm::vec2 stepXA = {dx * cosA, dx * sinA};
   const glm::vec2 stepYA = {-dy * sinA, dy * cosA};
   const glm::vec2 stepXB = {dx * cosB, dx * sinB};
   const glm::vec2 stepYB = {-dy * sinB, dy * cosB};

   const glm::vec2 halfA = a.size * 0.5f;
   const glm::vec2 halfB = b.size * 0.5f;

   glm::vec2 rowLocalA = a.WorldToLocalSpace(startWorld);
   glm::vec2 rowLocalB = b.WorldToLocalSpace(startWorld);

   for (uint32_t sy = 0; sy < stepsY; ++sy)
   {
      glm::vec2 localA = rowLocalA;
      glm::vec2 localB = rowLocalB;

      for (uint32_t sx = 0; sx < stepsX; ++sx)
      {
         if (std::abs(localA.x) <= halfA.x && std::abs(localA.y) <= halfA.y
             && std::abs(localB.x) <= halfB.x && std::abs(localB.y) <= halfB.y)
         {
            bool opaqueA = true;
            if (aHasAlpha)
            {
               const glm::vec2 uvA = a.LocalSpaceToUV(localA);
               opaqueA = a.alphaMask->IsOpaqueAtUV(uvA.x, uvA.y);
            }
            if (opaqueA)
            {
               if (!bHasAlpha)
               {
                  return true;
               }
               const glm::vec2 uvB = b.LocalSpaceToUV(localB);
               if (b.alphaMask->IsOpaqueAtUV(uvB.x, uvB.y))
               {
                  return true;
               }
            }
         }

         localA += stepXA;
         localB += stepXB;
      }

      rowLocalA += stepYA;
      rowLocalB += stepYB;
   }

   return false;
}

inline RasterizedTileSet
RasterizeSpriteTiles(const SpriteCollisionShape& shape, uint32_t tileSize, int32_t gridWidth,
                     int32_t gridHeight, bool computeSolidTiles)
{
   RasterizedTileSet result;
   if (!shape.IsValid() || tileSize == 0U || gridWidth <= 0 || gridHeight <= 0)
   {
      return result;
   }

   const auto [worldMin, worldMax] = shape.GetWorldAabb();
   const auto tileF = static_cast< float >(tileSize);

   const int32_t minTileX =
      std::max(0, static_cast< int32_t >(std::floor(worldMin.x / tileF)));
   const int32_t maxTileX =
      std::min(gridWidth - 1, static_cast< int32_t >(std::floor(worldMax.x / tileF)));
   const int32_t minTileY =
      std::max(0, static_cast< int32_t >(std::floor(worldMin.y / tileF)));
   const int32_t maxTileY =
      std::min(gridHeight - 1, static_cast< int32_t >(std::floor(worldMax.y / tileF)));

   if (minTileX > maxTileX || minTileY > maxTileY)
   {
      return result;
   }

   const size_t maxTiles =
      static_cast< size_t >(maxTileX - minTileX + 1) * static_cast< size_t >(maxTileY - minTileY + 1);
   result.boundingTiles.reserve(maxTiles);
   if (computeSolidTiles)
   {
      result.solidTiles.reserve(maxTiles);
   }

   for (int32_t ty = minTileY; ty <= maxTileY; ++ty)
   {
      const float y0 = static_cast< float >(ty) * tileF;
      const float y1 = y0 + tileF;
      for (int32_t tx = minTileX; tx <= maxTileX; ++tx)
      {
         const float x0 = static_cast< float >(tx) * tileF;
         const float x1 = x0 + tileF;
         const glm::vec2 boxMin{x0, y0};
         const glm::vec2 boxMax{x1, y1};

         if (!shape.OverlapsAabb(boxMin, boxMax))
         {
            continue;
         }

         result.boundingTiles.emplace_back(tx, ty);
         if (computeSolidTiles && shape.OverlapsAabbOpaque(boxMin, boxMax))
         {
            result.solidTiles.emplace_back(tx, ty);
         }
      }
   }

   return result;
}

[[nodiscard]] inline glm::vec2
ComputeOpaqueBoundingSize(const AlphaMask* mask, const glm::vec4& uvRect,
                          const glm::vec2& quadSize, const glm::vec2& fallbackFraction = {0.65f, 0.92f})
{
   if (quadSize.x <= 0.0f || quadSize.y <= 0.0f)
   {
      return {};
   }

   if (mask == nullptr || !mask->IsValid() || !mask->HasTransparency() || !mask->HasAnyOpaque())
   {
      return quadSize * fallbackFraction;
   }

   const float u0 = std::clamp(std::min(uvRect.x, uvRect.z), 0.0f, 1.0f);
   const float u1 = std::clamp(std::max(uvRect.x, uvRect.z), 0.0f, 1.0f);
   const float v0 = std::clamp(std::min(uvRect.y, uvRect.w), 0.0f, 1.0f);
   const float v1 = std::clamp(std::max(uvRect.y, uvRect.w), 0.0f, 1.0f);
   const float uvSpanX = std::max(u1 - u0, 1e-4f);
   const float uvSpanY = std::max(v1 - v0, 1e-4f);

   const auto widthF = static_cast< float >(mask->GetWidth());
   const auto heightF = static_cast< float >(mask->GetHeight());
   const uint32_t txMin =
      std::min(static_cast< uint32_t >(std::floor(u0 * widthF)), mask->GetWidth() - 1U);
   const uint32_t tyMin =
      std::min(static_cast< uint32_t >(std::floor(v0 * heightF)), mask->GetHeight() - 1U);
   const uint32_t txMax = std::clamp(
      static_cast< uint32_t >(std::max< int64_t >(0, static_cast< int64_t >(std::ceil(u1 * widthF)) - 1)),
      txMin, mask->GetWidth() - 1U);
   const uint32_t tyMax = std::clamp(
      static_cast< uint32_t >(std::max< int64_t >(0, static_cast< int64_t >(std::ceil(v1 * heightF)) - 1)),
      tyMin, mask->GetHeight() - 1U);

   uint32_t minOpaqueX = txMax + 1U;
   uint32_t maxOpaqueX = 0U;
   uint32_t minOpaqueY = tyMax + 1U;
   uint32_t maxOpaqueY = 0U;
   bool foundOpaque = false;

   for (uint32_t ty = tyMin; ty <= tyMax; ++ty)
   {
      for (uint32_t tx = txMin; tx <= txMax; ++tx)
      {
         if (mask->IsOpaqueAtTexel(tx, ty))
         {
            minOpaqueX = std::min(minOpaqueX, tx);
            maxOpaqueX = std::max(maxOpaqueX, tx);
            minOpaqueY = std::min(minOpaqueY, ty);
            maxOpaqueY = std::max(maxOpaqueY, ty);
            foundOpaque = true;
         }
      }
   }

   if (!foundOpaque)
   {
      return quadSize * fallbackFraction;
   }

   const float fracX =
      static_cast< float >(maxOpaqueX - minOpaqueX + 1U) / (widthF * uvSpanX);
   const float fracY =
      static_cast< float >(maxOpaqueY - minOpaqueY + 1U) / (heightF * uvSpanY);
   return {
      quadSize.x * std::clamp(fracX, 0.1f, 1.0f),
      quadSize.y * std::clamp(fracY, 0.1f, 1.0f),
   };
}

} // namespace looper
