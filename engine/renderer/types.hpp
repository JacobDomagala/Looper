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
   EMITTER = 6,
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
   glm::vec4 postFx = {};   // rewind intensity, rewind time (s), smear dir X, smear dir Y
   glm::vec4 fogOfWar = {};       // active, exploredBrightness, exploredDesaturation, exploreMemory
   glm::vec4 fogWorldBounds = {}; // worldOrigin.xy, worldSize.xy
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

inline constexpr uint32_t NUM_LAYERS = 14;
inline constexpr float LAYER_0 = 0.00f;
inline constexpr float LAYER_1 = 0.05f;
inline constexpr float LAYER_2 = 0.10f;
inline constexpr float LAYER_3 = 0.15f;
inline constexpr float LAYER_4 = 0.20f;
inline constexpr float LAYER_5 = 0.25f;
inline constexpr float LAYER_6 = 0.30f;
inline constexpr float LAYER_7 = 0.35f;
inline constexpr float LAYER_8 = 0.40f;
inline constexpr float LAYER_9 = 0.45f;
inline constexpr float LAYER_10 = 0.50f;

// Dedicated gameplay layers strictly ordered between level tiles/props (layers 2..10, z >= 0.10)
// and standing living characters (layer 1, z = 0.05):
//   level tiles (2..10) < blood pools (11) < fallen bodies (12) < dropped loot (13) < living actors (1) < projectiles (0)
inline constexpr int32_t LAYER_BLOOD_POOL_INDEX = 11;
inline constexpr int32_t LAYER_FALLEN_ACTOR_INDEX = 12;
inline constexpr int32_t LAYER_LOOT_INDEX = 13;
inline constexpr float LAYER_BLOOD_POOL = 0.090f;
inline constexpr float LAYER_FALLEN_ACTOR = 0.080f;
inline constexpr float LAYER_LOOT = 0.065f;

inline constexpr std::array< float, NUM_LAYERS > LAYERS = {
   LAYER_0, LAYER_1, LAYER_2, LAYER_3, LAYER_4, LAYER_5,          LAYER_6,
   LAYER_7, LAYER_8, LAYER_9, LAYER_10, LAYER_BLOOD_POOL, LAYER_FALLEN_ACTOR, LAYER_LOOT,
};

// Back-to-front draw order (descending Z depth) for accurate alpha blending and depth layering.
inline constexpr std::array< uint32_t, NUM_LAYERS > LAYER_DRAW_ORDER = {
   10U,
   9U,
   8U,
   7U,
   6U,
   5U,
   4U,
   3U,
   2U,
   static_cast< uint32_t >(LAYER_BLOOD_POOL_INDEX),
   static_cast< uint32_t >(LAYER_FALLEN_ACTOR_INDEX),
   static_cast< uint32_t >(LAYER_LOOT_INDEX),
   1U,
   0U,
};

[[nodiscard]] constexpr int32_t
LayerIndexFromDepth(float depth)
{
   int32_t bestIdx = 0;
   float bestDiff = (depth >= LAYERS.at(0)) ? (depth - LAYERS.at(0)) : (LAYERS.at(0) - depth);
   for (uint32_t i = 1U; i < NUM_LAYERS; ++i)
   {
      const float z = LAYERS.at(i);
      const float diff = (depth >= z) ? (depth - z) : (z - depth);
      if (diff < bestDiff)
      {
         bestDiff = diff;
         bestIdx = static_cast< int32_t >(i);
      }
   }
   return bestIdx;
}

} // namespace looper::renderer
