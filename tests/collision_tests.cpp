#include "game/collision.hpp"
#include "game/path_finder.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace {

void
Require(bool condition, const char* message)
{
   if (!condition)
   {
      throw std::runtime_error(message);
   }
}

std::vector< uint8_t >
MakeRgbaImage(uint32_t width, uint32_t height, uint8_t alpha)
{
   std::vector< uint8_t > bytes(static_cast< size_t >(width) * height * 4U, 255U);
   for (size_t i = 0; i < static_cast< size_t >(width) * height; ++i)
   {
      bytes.at((i * 4U) + 3U) = alpha;
   }
   return bytes;
}

void
SetRectAlpha(std::vector< uint8_t >& bytes, uint32_t imgW, uint32_t x0, uint32_t y0, uint32_t x1,
             uint32_t y1, uint8_t alpha)
{
   for (uint32_t y = y0; y < y1; ++y)
   {
      for (uint32_t x = x0; x < x1; ++x)
      {
         const size_t idx = (static_cast< size_t >(y) * imgW) + x;
         bytes.at((idx * 4U) + 3U) = alpha;
      }
   }
}

void
TestAlphaMaskBasics()
{
   const auto solidBytes = MakeRgbaImage(16, 16, 255U);
   const auto solidMask = looper::AlphaMask::FromRgba(solidBytes.data(), 16, 16);
   Require(solidMask.IsValid(), "Solid mask should be valid");
   Require(!solidMask.HasTransparency(), "Fully opaque mask should not flag transparency");
   Require(solidMask.HasAnyOpaque(), "Fully opaque mask should report opaque pixels");
   Require(solidMask.IsOpaqueAtUV(0.25f, 0.75f), "Solid mask must be opaque everywhere");

   const auto clearBytes = MakeRgbaImage(16, 16, 0U);
   const auto clearMask = looper::AlphaMask::FromRgba(clearBytes.data(), 16, 16);
   Require(clearMask.IsValid(), "Transparent mask should be valid");
   Require(clearMask.HasTransparency(), "Transparent mask should flag transparency");
   Require(!clearMask.HasAnyOpaque(), "Transparent mask should have no opaque pixels");
   Require(!clearMask.IsOpaqueAtUV(0.5f, 0.5f), "Transparent mask must not block");

   // Alpha threshold test: 31 is transparent, 32 is solid.
   auto thresholdBytes = MakeRgbaImage(4, 1, 0U);
   thresholdBytes.at((1U * 4U) + 3U) =
      static_cast< uint8_t >(looper::COLLISION_ALPHA_THRESHOLD - 1U);
   thresholdBytes.at((2U * 4U) + 3U) = looper::COLLISION_ALPHA_THRESHOLD;
   const auto thresholdMask = looper::AlphaMask::FromRgba(thresholdBytes.data(), 4, 1);
   Require(!thresholdMask.IsOpaqueAtTexel(1, 0), "Alpha below threshold must be transparent");
   Require(thresholdMask.IsOpaqueAtTexel(2, 0), "Alpha at threshold must be solid");

   // Exact UV rect boundary without bleeding into neighboring texels.
   auto splitBytes = MakeRgbaImage(100, 100, 0U);
   SetRectAlpha(splitBytes, 100, 50, 0, 100, 100, 255U);
   const auto splitMask = looper::AlphaMask::FromRgba(splitBytes.data(), 100, 100);
   Require(!splitMask.HasOpaqueInUVRect({0.0f, 0.0f}, {0.5f, 1.0f}),
           "Left half [0, 0.5) must not bleed into solid right half [0.5, 1.0)");
   Require(splitMask.HasOpaqueInUVRect({0.5f, 0.0f}, {1.0f, 1.0f}),
           "Right half [0.5, 1.0) must detect opaque texels");
}

void
TestRasterizationAndAlphaCollision()
{
   // 1. Tile-aligned 64x64 solid sprite at (32, 32) covers exact 2x2 = 4 tiles at tileSize=32.
   const looper::SpriteCollisionShape alignedBox = {
      .position = {32.0f, 32.0f},
      .size = {64.0f, 64.0f},
      .angle = 0.0f,
      .uvRect = {0.0f, 0.0f, 1.0f, 1.0f},
      .alpha = 1.0f,
      .alphaMask = nullptr,
   };
   const auto alignedTiles = looper::RasterizeSpriteTiles(alignedBox, 32U, 10, 10, true);
   Require(alignedTiles.boundingTiles.size() == 4U && alignedTiles.solidTiles.size() == 4U,
           "Tile-aligned 64x64 sprite must occupy exact 2x2 tiles");

   // 2. Large 256x256 solid sprite must NOT have hollow interior.
   const looper::SpriteCollisionShape largeBox = {
      .position = {128.0f, 128.0f},
      .size = {256.0f, 256.0f},
      .angle = 0.0f,
      .uvRect = {0.0f, 0.0f, 1.0f, 1.0f},
      .alpha = 1.0f,
      .alphaMask = nullptr,
   };
   const auto largeTiles = looper::RasterizeSpriteTiles(largeBox, 32U, 16, 16, true);
   Require(largeTiles.solidTiles.size() == 64U,
           "256x256 solid sprite must fill all 8x8 interior tiles without holes");

   // 3. Small 16x16 sprite (smaller than 32px tile) must still register its tile.
   const looper::SpriteCollisionShape smallBox = {
      .position = {48.0f, 48.0f},
      .size = {16.0f, 16.0f},
      .angle = 0.0f,
      .uvRect = {0.0f, 0.0f, 1.0f, 1.0f},
      .alpha = 1.0f,
      .alphaMask = nullptr,
   };
   const auto smallTiles = looper::RasterizeSpriteTiles(smallBox, 32U, 10, 10, true);
   Require(smallTiles.solidTiles.size() == 1U
              && smallTiles.solidTiles.front() == looper::Tile{1, 1},
           "Small 16x16 sprite must occupy its containing tile");

   // 4. L-shaped 128x128 sprite: top-right quadrant (x in [64,128), y_img in [0,64)) transparent.
   // Remember image row 0 is world +Y (top of sprite).
   auto lBytes = MakeRgbaImage(128, 128, 255U);
   SetRectAlpha(lBytes, 128, 64, 0, 128, 64, 0U);
   const auto lMask = looper::AlphaMask::FromRgba(lBytes.data(), 128, 128);

   const looper::SpriteCollisionShape lSprite = {
      .position = {64.0f, 64.0f},
      .size = {128.0f, 128.0f},
      .angle = 0.0f,
      .uvRect = {0.0f, 0.0f, 1.0f, 1.0f},
      .alpha = 1.0f,
      .alphaMask = &lMask,
   };
   const auto lTiles = looper::RasterizeSpriteTiles(lSprite, 32U, 10, 10, true);
   Require(lTiles.boundingTiles.size() == 16U, "L-sprite OBB must cover all 16 spatial tiles");
   Require(lTiles.solidTiles.size() == 12U,
           "L-sprite must mark only the 12 opaque tiles as blocking (4 transparent tiles free)");
   Require(!lSprite.IsPointOpaque({96.0f, 96.0f}),
           "Transparent top-right quadrant must be non-blocking");
   Require(lSprite.IsPointOpaque({32.0f, 96.0f}), "Opaque top-left quadrant must be blocking");
   Require(lSprite.IsPointOpaque({96.0f, 32.0f}), "Opaque bottom-right quadrant must be blocking");
   Require(!lSprite.OverlapsCircleOpaque({96.0f, 96.0f}, 16.0f),
           "Circle fully inside transparent quadrant must not collide");
   Require(lSprite.OverlapsCircleOpaque({72.0f, 96.0f}, 12.0f),
           "Circle reaching across transparent edge into solid wall must collide");

   // 5. Atlas UV crop: 2x2 sheet where top-left cell is opaque and top-right cell is transparent.
   auto atlasBytes = MakeRgbaImage(64, 64, 0U);
   SetRectAlpha(atlasBytes, 64, 0, 0, 32, 32, 255U);
   const auto atlasMask = looper::AlphaMask::FromRgba(atlasBytes.data(), 64, 64);

   const looper::SpriteCollisionShape atlasSolidCell = {
      .position = {32.0f, 32.0f},
      .size = {64.0f, 64.0f},
      .angle = 0.0f,
      .uvRect = {0.0f, 0.0f, 0.5f, 0.5f},
      .alpha = 1.0f,
      .alphaMask = &atlasMask,
   };
   const looper::SpriteCollisionShape atlasEmptyCell = {
      .position = {32.0f, 32.0f},
      .size = {64.0f, 64.0f},
      .angle = 0.0f,
      .uvRect = {0.5f, 0.0f, 1.0f, 0.5f},
      .alpha = 1.0f,
      .alphaMask = &atlasMask,
   };
   Require(atlasSolidCell.IsPointOpaque({32.0f, 32.0f}), "Opaque atlas cell must block");
   Require(!atlasEmptyCell.IsPointOpaque({32.0f, 32.0f}), "Transparent atlas cell must not block");

   // 6. Rotated 45-degree sprite with transparent outer border (only center 50% opaque).
   auto borderBytes = MakeRgbaImage(64, 64, 0U);
   SetRectAlpha(borderBytes, 64, 16, 16, 48, 48, 255U);
   const auto borderMask = looper::AlphaMask::FromRgba(borderBytes.data(), 64, 64);
   const looper::SpriteCollisionShape rotatedSprite = {
      .position = {160.0f, 160.0f},
      .size = {128.0f, 128.0f},
      .angle = std::numbers::pi_v< float > / 4.0f,
      .uvRect = {0.0f, 0.0f, 1.0f, 1.0f},
      .alpha = 1.0f,
      .alphaMask = &borderMask,
   };
   const auto rotatedTiles = looper::RasterizeSpriteTiles(rotatedSprite, 32U, 12, 12, true);
   Require(rotatedTiles.solidTiles.size() < rotatedTiles.boundingTiles.size(),
           "Rotated sprite with transparent margins must occupy fewer solid tiles than OBB tiles");
   Require(rotatedSprite.IsPointOpaque({160.0f, 160.0f}),
           "Rotated sprite opaque center must be blocking");
   // Corner of the rotated OBB along +X axis is at distance 64*sqrt(2) ~= 90.5; at +70 it's in the
   // transparent margin inside the OBB.
   Require(rotatedSprite.ContainsPoint({160.0f + 70.0f, 160.0f}),
           "Test point should lie inside rotated OBB");
   Require(!rotatedSprite.IsPointOpaque({160.0f + 70.0f, 160.0f}),
           "Transparent corner of rotated sprite must be non-blocking");

   // 7. Pixel-exact sprite-vs-sprite overlap: two sprites with 16px transparent margins around
   // their 64x64 solid centers (total 128x128, solid half-width = 32px).
   // Their OBBs overlap when centers are 70px apart, but their solid cores are 6px apart -> NO hit!
   // At 63px apart, their solid cores overlap by 1px -> HIT!
   const looper::SpriteCollisionShape spriteA = {
      .position = {100.0f, 100.0f},
      .size = {128.0f, 128.0f},
      .angle = 0.0f,
      .uvRect = {0.0f, 0.0f, 1.0f, 1.0f},
      .alpha = 1.0f,
      .alphaMask = &borderMask,
   };
   looper::SpriteCollisionShape spriteB = spriteA;
   spriteB.position = {170.0f, 100.0f};
   Require(looper::DoShapesOverlapObb(spriteA, spriteB),
           "Outer OBBs should overlap when 70px apart");
   Require(!looper::DoShapesOverlapOpaque(spriteA, spriteB),
           "Sprites must NOT collide when only their transparent margins overlap");

   spriteB.position = {164.0f, 100.0f};
   Require(!looper::DoShapesOverlapOpaque(spriteA, spriteB),
           "Flush touching solid edges (64px apart) must not register as overlapping");

   spriteB.position = {163.0f, 100.0f};
   Require(looper::DoShapesOverlapOpaque(spriteA, spriteB),
           "1px overlap of solid texture cores must register as colliding");
}

void
TestPathFinderFinerGridAndCornerSafety()
{
   looper::PathFinder pf;
   pf.InitializeGrid({320, 320}, 32U);
   Require(pf.GetGridWidth() == 10 && pf.GetGridHeight() == 10,
           "320x320 grid at tileSize=32 must be 10x10");

   // Non-divisible level size rounds up safely.
   looper::PathFinder oddPf;
   oddPf.InitializeGrid({300, 300}, 32U);
   Require(oddPf.GetGridWidth() == 10 && oddPf.GetGridHeight() == 10,
           "300x300 grid at tileSize=32 must round up to 10x10");

   // Block a vertical wall at x = 4 from y = 0..8, leaving only a 1-tile (32px) doorway at (4, 9).
   constexpr looper::Object::ID wallID = 100U;
   for (int32_t y = 0; y <= 8; ++y)
   {
      pf.SetNodeOccupied({4, y}, wallID);
   }

   const auto path = pf.GetPath({48.0f, 48.0f}, {272.0f, 48.0f});
   Require(!path.empty(), "PathFinder must route through 32px doorway");
   for (const auto nodeID : path)
   {
      const auto& node = pf.GetNodeFromID(nodeID);
      Require(!node.occupied_, "Path must never pass through occupied tiles");
   }
   const bool passedDoorway = std::ranges::any_of(path, [&pf](looper::NodeID id) {
      return pf.GetNodeFromID(id).tile_ == looper::Tile{4, 9};
   });
   Require(passedDoorway, "Path must pass through the open (4, 9) doorway");

   // Diagonal corner-cutting check: close the doorway at (4, 9) so (4, 0..9) completely seals x=4.
   pf.SetNodeOccupied({4, 9}, wallID);
   const auto blockedPath = pf.GetPath({48.0f, 48.0f}, {272.0f, 48.0f});
   Require(blockedPath.empty(), "Completely sealed map must return an empty path");

   // Diagonal wall check: block (2, 1) and (1, 2) so diagonal step (1, 1) -> (2, 2) cannot cut corner.
   looper::PathFinder diagPf;
   diagPf.InitializeGrid({128, 128}, 32U);
   diagPf.SetNodeOccupied({2, 1}, wallID);
   diagPf.SetNodeOccupied({1, 2}, wallID);
   const auto diagPath = diagPf.GetPath({48.0f, 48.0f}, {80.0f, 80.0f});
   Require(!diagPath.empty(), "Path should detour around diagonal corner wall");
   Require(diagPath.size() > 1U, "Diagonal corner wall must forbid direct 1-step corner cut");
}

} // namespace

int
main()
try
{
   TestAlphaMaskBasics();
   TestRasterizationAndAlphaCollision();
   TestPathFinderFinerGridAndCornerSafety();
   std::cout << "Collision alpha mask, rasterization, and PathFinder tests passed\n";
   return EXIT_SUCCESS;
}
catch (const std::exception& error)
{
   std::cerr << "collision_tests failed: " << error.what() << '\n';
   return EXIT_FAILURE;
}
