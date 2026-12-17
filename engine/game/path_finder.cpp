#include "path_finder.hpp"
#include "level.hpp"
#include "utils/assert.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <queue>
#include <utility>

namespace looper {

namespace {
[[nodiscard]] float
OctileHeuristic(const Tile& a, const Tile& b)
{
   const auto dx = static_cast< float >(std::abs(a.first - b.first));
   const auto dy = static_cast< float >(std::abs(a.second - b.second));
   const float minD = std::min(dx, dy);
   const float maxD = std::max(dx, dy);
   return maxD + ((std::numbers::sqrt2_v< float > - 1.0f) * minD);
}
} // namespace

PathFinder::PathFinder(Level* level, std::vector< Node >&& nodes)
   : nodes_(std::move(nodes)), levelHandle_(level)
{
}

void
PathFinder::InitializeEmpty(Level* level)
{
   levelHandle_ = level;
}

void
PathFinder::Initialize(Level* level)
{
   InitializeEmpty(level);
   InitializeGrid(levelHandle_->GetSize(), levelHandle_->GetTileSize());
}

void
PathFinder::InitializeGrid(const glm::ivec2& levelSize, uint32_t tileSize)
{
   levelSize_ = levelSize;
   tileSize_ = std::max< uint32_t >(tileSize, 1U);

   const auto grad = static_cast< int32_t >(tileSize_);
   gridWidth_ = std::max(1, (levelSize_.x + grad - 1) / grad);
   gridHeight_ = std::max(1, (levelSize_.y + grad - 1) / grad);

   const auto halfTile = static_cast< float >(grad) * 0.5f;
   const glm::vec2 offset{halfTile, halfTile};

   nodes_.clear();
   nodes_.reserve(static_cast< size_t >(gridWidth_) * static_cast< size_t >(gridHeight_));
   nodesModifiedLastFrame_.clear();
   searchGeneration_ = 0U;

   for (int32_t y = 0; y < gridHeight_; ++y)
   {
      for (int32_t x = 0; x < gridWidth_; ++x)
      {
         const auto nodeId = x + (y * gridWidth_);
         nodes_.emplace_back(glm::ivec2{x, y},
                             glm::vec2(static_cast< float >(x * grad),
                                       static_cast< float >(y * grad))
                                + offset,
                             nodeId);
      }
   }

   initialized_ = true;
}

int32_t
PathFinder::GetGridWidth() const
{
   return gridWidth_;
}

int32_t
PathFinder::GetGridHeight() const
{
   return gridHeight_;
}

uint32_t
PathFinder::GetTileSize() const
{
   return tileSize_;
}

bool
PathFinder::IsValidTile(const Tile& tile) const
{
   return tile.first >= 0 && tile.first < gridWidth_ && tile.second >= 0
          && tile.second < gridHeight_;
}

const std::vector< Node >&
PathFinder::GetAllNodes() const
{
   return nodes_;
}

std::vector< Node >&
PathFinder::GetAllNodes()
{
   return nodes_;
}

NodeID
PathFinder::GetNodeIDFromPosition(const glm::vec2& position)
{
   if (position.x < 0.0f || position.y < 0.0f || position.x >= static_cast< float >(levelSize_.x)
       || position.y >= static_cast< float >(levelSize_.y))
   {
      return INVALID_NODE;
   }

   const auto tileF = static_cast< float >(tileSize_);
   const int32_t tx = std::clamp(static_cast< int32_t >(std::floor(position.x / tileF)), 0,
                                 gridWidth_ - 1);
   const int32_t ty = std::clamp(static_cast< int32_t >(std::floor(position.y / tileF)), 0,
                                 gridHeight_ - 1);
   return GetNodeFromTile({tx, ty}).nodeId_;
}

Node&
PathFinder::GetNodeFromPosition(const glm::vec2& position)
{
   const auto tileF = static_cast< float >(tileSize_);
   const int32_t tx = std::clamp(static_cast< int32_t >(std::floor(position.x / tileF)), 0,
                                 gridWidth_ - 1);
   const int32_t ty = std::clamp(static_cast< int32_t >(std::floor(position.y / tileF)), 0,
                                 gridHeight_ - 1);
   return GetNodeFromTile({tx, ty});
}

Node&
PathFinder::GetNodeFromID(NodeID ID)
{
   utils::Assert(ID != INVALID_NODE && static_cast< size_t >(ID) < nodes_.size(),
                 fmt::format("Trying to access a node with ID = {} which doesn't exist!\n", ID));
   return nodes_.at(static_cast< size_t >(ID));
}

NodeID
PathFinder::GetNodeIDFromTile(const Tile& tile)
{
   return GetNodeFromTile(tile).nodeId_;
}

Node&
PathFinder::GetNodeFromTile(const Tile& tile)
{
   return nodes_.at(static_cast< size_t >(tile.first)
                    + (static_cast< size_t >(tile.second) * static_cast< size_t >(gridWidth_)));
}

const Node&
PathFinder::GetNodeFromTile(const Tile& tile) const
{
   return nodes_.at(static_cast< size_t >(tile.first)
                    + (static_cast< size_t >(tile.second) * static_cast< size_t >(gridWidth_)));
}

std::vector< NodeID >
PathFinder::GetPath(const glm::vec2& source, const glm::vec2& destination)
{
   if (!initialized_ || nodes_.empty())
   {
      return {};
   }

   const NodeID startID = GetNodeIDFromPosition(source);
   const NodeID endID = GetNodeIDFromPosition(destination);
   if (startID == INVALID_NODE || endID == INVALID_NODE || startID == endID)
   {
      return {};
   }

   ++searchGeneration_;
   if (searchGeneration_ == 0U)
   {
      for (auto& node : nodes_)
      {
         node.searchGeneration_ = 0U;
      }
      searchGeneration_ = 1U;
   }

   const auto prepareNode = [this](Node& node) {
      if (node.searchGeneration_ != searchGeneration_)
      {
         node.searchGeneration_ = searchGeneration_;
         node.parentNode_ = INVALID_NODE;
         node.visited_ = false;
         node.localCost_ = std::numeric_limits< float >::max();
         node.globalCost_ = std::numeric_limits< float >::max();
      }
   };

   auto& nodeStart = GetNodeFromID(startID);
   auto& nodeEnd = GetNodeFromID(endID);
   prepareNode(nodeStart);
   prepareNode(nodeEnd);

   nodeStart.localCost_ = 0.0f;
   nodeStart.globalCost_ = OctileHeuristic(nodeStart.tile_, nodeEnd.tile_);

   using QueueEntry = std::pair< float, NodeID >;
   std::priority_queue< QueueEntry, std::vector< QueueEntry >, std::greater<> > openSet;
   openSet.emplace(nodeStart.globalCost_, startID);

   static constexpr std::array< std::pair< int32_t, int32_t >, 8 > DIRECTIONS = {{
      {1, 0},
      {-1, 0},
      {0, 1},
      {0, -1},
      {1, 1},
      {-1, 1},
      {1, -1},
      {-1, -1},
   }};

   while (!openSet.empty())
   {
      const auto [curF, currentID] = openSet.top();
      openSet.pop();
      (void)curF;

      if (currentID == endID)
      {
         break;
      }

      auto& nodeCurrent = GetNodeFromID(currentID);
      if (nodeCurrent.visited_)
      {
         continue;
      }
      nodeCurrent.visited_ = true;

      const int32_t cx = nodeCurrent.tile_.first;
      const int32_t cy = nodeCurrent.tile_.second;

      for (const auto& [dx, dy] : DIRECTIONS)
      {
         const int32_t nx = cx + dx;
         const int32_t ny = cy + dy;
         if (nx < 0 || nx >= gridWidth_ || ny < 0 || ny >= gridHeight_)
         {
            continue;
         }

         const bool isDiagonal = (dx != 0) && (dy != 0);
         if (isDiagonal)
         {
            // Prevent cutting across blocked diagonal corners.
            if (GetNodeFromTile({cx + dx, cy}).occupied_
                || GetNodeFromTile({cx, cy + dy}).occupied_)
            {
               continue;
            }
         }

         auto& nodeNeighbour = GetNodeFromTile({nx, ny});
         if (nodeNeighbour.occupied_)
         {
            continue;
         }

         prepareNode(nodeNeighbour);
         if (nodeNeighbour.visited_)
         {
            continue;
         }

         const float stepCost = isDiagonal ? std::numbers::sqrt2_v< float > : 1.0f;
         const float candidateG = nodeCurrent.localCost_ + stepCost;
         if (candidateG < nodeNeighbour.localCost_)
         {
            nodeNeighbour.parentNode_ = currentID;
            nodeNeighbour.localCost_ = candidateG;
            nodeNeighbour.globalCost_ =
               candidateG + OctileHeuristic(nodeNeighbour.tile_, nodeEnd.tile_);
            openSet.emplace(nodeNeighbour.globalCost_, nodeNeighbour.nodeId_);
         }
      }
   }

   if (nodeEnd.searchGeneration_ != searchGeneration_ || nodeEnd.parentNode_ == INVALID_NODE)
   {
      return {};
   }

   std::vector< NodeID > nodePath;
   const Node* currentNode = &nodeEnd;
   while (*currentNode != nodeStart)
   {
      nodePath.push_back(currentNode->nodeId_);
      if (currentNode->parentNode_ != INVALID_NODE)
      {
         currentNode = &GetNodeFromID(currentNode->parentNode_);
      }
      else
      {
         return {};
      }
   }

   return nodePath;
}

void
PathFinder::SetObjectOnNode(const Tile& nodeCoords, Object::ID objectID)
{
   if (nodeCoords != INVALID_TILE && IsValidTile(nodeCoords))
   {
      auto& nodeFound = GetNodeFromTile(nodeCoords);
      if (stl::find(nodeFound.objectsOnThisNode_, objectID) == nodeFound.objectsOnThisNode_.end())
      {
         nodeFound.objectsOnThisNode_.push_back(objectID);
      }
   }
}

void
PathFinder::SetObjectOffNode(const Tile& nodeCoords, Object::ID objectID)
{
   if (nodeCoords != INVALID_TILE && IsValidTile(nodeCoords))
   {
      auto& nodeAtTile = GetNodeFromTile(nodeCoords);
      auto const objectFound = stl::find(nodeAtTile.objectsOnThisNode_, objectID);

      if (objectFound != nodeAtTile.objectsOnThisNode_.end())
      {
         nodeAtTile.objectsOnThisNode_.erase(objectFound);
      }
   }
}

void
PathFinder::SetNodeOccupied(const Tile& nodeCoords, Object::ID objectID)
{
   if (nodeCoords != INVALID_TILE && IsValidTile(nodeCoords))
   {
      auto& nodeAtTile = GetNodeFromTile(nodeCoords);
      if (stl::find(nodeAtTile.objectsOccupyingThisNode_, objectID)
          == nodeAtTile.objectsOccupyingThisNode_.end())
      {
         const bool wasOccupied = nodeAtTile.occupied_;
         nodeAtTile.occupied_ = true;
         nodeAtTile.objectsOccupyingThisNode_.push_back(objectID);
         if (!wasOccupied)
         {
            nodesModifiedLastFrame_.insert(nodeAtTile.tile_);
         }
      }
   }
}

void
PathFinder::SetNodeFreed(const Tile& nodeCoords, Object::ID objectID)
{
   if (nodeCoords != INVALID_TILE && IsValidTile(nodeCoords))
   {
      auto& nodeAtTile = GetNodeFromTile(nodeCoords);

      auto const objectFound = stl::find(nodeAtTile.objectsOccupyingThisNode_, objectID);

      if (objectFound == nodeAtTile.objectsOccupyingThisNode_.end())
      {
         Logger::Warn("PathFinder::SetNodeFreed object (ID:{}) not found!", objectID);
      }
      else
      {
         nodeAtTile.objectsOccupyingThisNode_.erase(objectFound);

         if (nodeAtTile.objectsOccupyingThisNode_.empty())
         {
            nodeAtTile.occupied_ = false;
            nodesModifiedLastFrame_.insert(nodeAtTile.tile_);
         }
      }
   }
}

void
PathFinder::SetInitialized()
{
   initialized_ = true;
}

bool
PathFinder::IsInitialized() const
{
   return initialized_;
}

void
PathFinder::ClearPerFrameData()
{
   nodesModifiedLastFrame_.clear();
}

const std::unordered_set< Tile, TileHash >&
PathFinder::GetNodesModifiedLastFrame() const
{
   return nodesModifiedLastFrame_;
}

} // namespace looper
