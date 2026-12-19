#pragma once

#include <glm/glm.hpp>

#include <array>
#include <ranges>
#include <string>

namespace looper {

enum class ObjectType
{
   NONE = 0,
   ENEMY = 1,
   PLAYER = 2,
   OBJECT = 3,
   ANIMATION_POINT = 4,
   EDITOR_OBJECT = 5,
   PATHFINDER_NODE = 8
};

namespace stl = std::ranges;

using NodeID = int32_t;
constexpr NodeID INVALID_NODE = -1;

using byte_vec4 = glm::tvec4< uint8_t >;
using Tile = std::pair< int32_t, int32_t >;

constexpr Tile INVALID_TILE = Tile{-1, -1};

} // namespace looper

namespace looper::renderer {

enum class PrimitiveType
{
   TRIANGLE,
   LINE
};

enum class RotationType
{
   degrees,
   radians
};

enum class SpriteType
{
   regular,
   alwaysOnTop
};

enum class ApplicationType
{
   EDITOR,
   GAME
};

enum class TextureType
{
   DIFFUSE_MAP = 0,
   MASK_MAP = 1,
   HEIGHT_MAP = 2,
   NORMAL_MAP = 3
};

// DIFFUSE_MAP MASK_MAP NORMAL_MAP HEIGHT_MAP
using TextureMaps = std::array< std::string, 4 >;
using TextureID = int32_t;
using TextureIDs = std::array< TextureID, 4 >;

struct UniformBufferObject
{
   alignas(16) glm::mat4 viewProj = {};
   glm::vec4 lighting = {}; // enabled, ambient, intensity, coverage scale
   glm::vec4 viewport = {}; // viewport size, lighting capture UV offset
};

struct SpriteSheetFrame
{
   uint32_t columns = 1;
   uint32_t rows = 1;
   uint32_t frameIndex = 0;

   [[nodiscard]] constexpr bool
   IsAtlas() const
   {
      return columns > 1U || rows > 1U;
   }

   [[nodiscard]] constexpr bool
   operator==(const SpriteSheetFrame&) const = default;
};

[[nodiscard]] constexpr float
PackSpriteSheetFrame(const SpriteSheetFrame& frame)
{
   if (!frame.IsAtlas() || frame.columns == 0U || frame.rows == 0U)
   {
      return 0.0f;
   }

   constexpr uint32_t maxGridDim = 63U;
   constexpr uint32_t maxFrameIndex = 4095U;
   const uint32_t cols = frame.columns > maxGridDim ? maxGridDim : frame.columns;
   const uint32_t rows = frame.rows > maxGridDim ? maxGridDim : frame.rows;
   const uint32_t totalCells = cols * rows;
   const uint32_t maxValidFrame = totalCells > 0U ? (totalCells - 1U) : 0U;
   const uint32_t clampedFrame =
      frame.frameIndex > maxValidFrame ? maxValidFrame : frame.frameIndex;
   const uint32_t safeFrame = clampedFrame > maxFrameIndex ? maxFrameIndex : clampedFrame;

   // Fits in 24 bits so IEEE-754 float represents the packed integer exactly.
   const uint32_t packed = (safeFrame << 12U) | (rows << 6U) | cols;
   return static_cast< float >(packed);
}

[[nodiscard]] constexpr SpriteSheetFrame
UnpackSpriteSheetFrame(float packedValue)
{
   if (packedValue < 1.0f)
   {
      return {};
   }

   const auto packed = static_cast< uint32_t >(packedValue);
   const uint32_t cols = packed & 0x3FU;
   const uint32_t rows = (packed >> 6U) & 0x3FU;
   const uint32_t frame = (packed >> 12U) & 0xFFFU;
   if (cols == 0U || rows == 0U)
   {
      return {};
   }

   return {.columns = cols, .rows = rows, .frameIndex = frame};
}

[[nodiscard]] constexpr float
PackOptionalTextureIDs(TextureID normalId, TextureID heightId)
{
   constexpr uint32_t maxEncodedId = 0xFFFU;
   const uint32_t encodedNormal =
      normalId >= 0 ? (static_cast< uint32_t >(normalId) + 1U > maxEncodedId
                          ? maxEncodedId
                          : static_cast< uint32_t >(normalId) + 1U)
                    : 0U;
   const uint32_t encodedHeight =
      heightId >= 0 ? (static_cast< uint32_t >(heightId) + 1U > maxEncodedId
                          ? maxEncodedId
                          : static_cast< uint32_t >(heightId) + 1U)
                    : 0U;
   // Fits in 24 bits (12 bits normal + 12 bits height) so IEEE-754 float represents it exactly.
   return static_cast< float >(encodedNormal | (encodedHeight << 12U));
}

struct PerInstanceBuffer
{
   alignas(16) glm::mat4 model = {};
   glm::vec4 color = {};
   // x: diffuse ID, y: mask ID + 1 (0 = none), z: packed (normal ID + 1) | ((height ID + 1) << 12),
   // w: packed SpriteSheetFrame (0 = full).
   glm::vec4 texSamples = {};
   // RGB: emission. W: opacity for lit sprites, -(opacity + 1) for unlit sprites.
   // Keep the stride at 112 bytes so MAX_NUM_SPRITES fits a 128 MiB storage buffer.
   glm::vec4 emissionOpacity = {0.0f, 0.0f, 0.0f, -1.0f};
};

static_assert(sizeof(PerInstanceBuffer) == 112);

using IndexType = uint32_t;

} // namespace looper::renderer
