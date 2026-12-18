#pragma once

#include "common.hpp"
#include "object.hpp"

#include <glm/glm.hpp>
#include <limits>
#include <unordered_set>
#include <vector>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

struct TileHash
{
   std::size_t
   operator()(const looper::Tile& pair) const
   {
      auto hash1 = std::hash< int32_t >{}(pair.first);
      auto hash2 = std::hash< int32_t >{}(pair.second);

      // Combine the two hash values. This is a common way to combine hashes
      // but there are other methods as well.
      return hash1 ^ (hash2 << 1);
   }
};

namespace looper {

class Level;

// Should be Tile probably
struct Node : public Object
{
   Node() : Object(ObjectType::PATHFINDER_NODE)
   {
   }

   Node(const glm::ivec2& coords, const glm::vec2& posOnMap, NodeID nodeID, bool occupied = false,
        std::vector< Object::ID > objectOccupying = {})
      : Object(ObjectType::PATHFINDER_NODE),
        tile_(coords.x, coords.y),
        position_(posOnMap),
        occupied_(occupied),
        nodeId_(nodeID),
        objectsOccupyingThisNode_(std::move(objectOccupying))
   {
   }

   // X.Y coords
   Tile tile_ = INVALID_TILE;

   glm::vec2 position_ = {};

   bool occupied_ = false;

   NodeID nodeId_ = INVALID_NODE;

   // A* search scratch fields (lazily reset via searchGeneration_)
   NodeID parentNode_ = INVALID_NODE;
   uint32_t searchGeneration_ = 0U;
   bool visited_ = false;
   float localCost_ = std::numeric_limits< float >::max();
   float globalCost_ = std::numeric_limits< float >::max();

   std::vector< Object::ID > objectsOccupyingThisNode_;
   std::vector< Object::ID > objectsOnThisNode_;
};

inline bool
operator==(const Node& left, const Node& right)
{
   return left.nodeId_ == right.nodeId_;
}

class PathFinder
{
 public:
   PathFinder() = default;
   PathFinder(Level* level, std::vector< Node >&& nodes);

   /**
    * \brief Initialize Pathfinder. This will create nodes for entire Level.
    *
    * \param[in] level Level that created Pathfinder
    */
   void
   Initialize(Level* level);

   void
   InitializeGrid(const glm::ivec2& levelSize, uint32_t tileSize);

   [[nodiscard]] int32_t
   GetGridWidth() const;

   [[nodiscard]] int32_t
   GetGridHeight() const;

   [[nodiscard]] uint32_t
   GetTileSize() const;

   /**
    * \brief Initialize Pathfinder. This will not create nodes.
    *
    * \param[in] level Level that created Pathfinder
    */
   void
   InitializeEmpty(Level* level);

   /**
    * \brief Mark Pathfinder as initialized
    */
   void
   SetInitialized();

   /**
    * \brief Check whether the Pathfinder is initialized
    *
    * \return Whether it's initialized
    */
   [[nodiscard]] bool
   IsInitialized() const;

   /**
    * \brief Get nodes (const version)
    *
    * \return Nodes vector
    */
   [[nodiscard]] const std::vector< Node >&
   GetAllNodes() const;

   /**
    * \brief Get nodes (non-const version)
    *
    * \return Nodes vector
    */
   std::vector< Node >&
   GetAllNodes();

   /**
    * \brief Get NodeID from position
    *
    * \param[in] position Position on the map
    *
    * \return NodeID
    */
   [[nodiscard]] NodeID
   GetNodeIDFromPosition(const glm::vec2& position);

   /**
    * \brief Get Node from position
    *
    * \param[in] position Position on the map
    *
    * \return Node
    */
   Node&
   GetNodeFromPosition(const glm::vec2& position);

   /**
    * \brief Get NodeID from tile
    *
    * \param[in] tile Tile on the map
    *
    * \return NodeID
    */
   [[nodiscard]] NodeID
   GetNodeIDFromTile(const Tile& tile);

   /**
    * \brief Get Node from tile
    *
    * \param[in] tile Tile on the map
    *
    * \return Node on that Tile
    */
   Node&
   GetNodeFromTile(const Tile& tile);

   [[nodiscard]] const Node&
   GetNodeFromTile(const Tile& tile) const;

   [[nodiscard]] bool
   IsValidTile(const Tile& tile) const;

   /**
    * \brief Get Node from NodeID
    *
    * \param[in] ID NodeID
    *
    * \return Node
    */
   Node&
   GetNodeFromID(NodeID ID);

   /**
    * \brief Get path from \c source to \c destination. Uses A* algorithm.
    *
    * \param[in] source Starting point on the map
    * \param[in] destination Destination on the map
    *
    * \return Nodes along the way
    */
   std::vector< NodeID >
   GetPath(const glm::vec2& source, const glm::vec2& destination);


   /**
    * \brief Assign GameObject to node (on the given tile)
    *
    * \param[in] nodeCoords Tile on the map
    * \param[in] objectID Object that resides on this node/tile
    */
   void
   SetObjectOnNode(const Tile& nodeCoords, Object::ID objectID);

   /**
    * \brief Remove GameObject from given node (on the given tile)
    *
    * \param[in] nodeCoords Tile on the map
    * \param[in] objectID Object that no longer resides on this node/tile
    */
   void
   SetObjectOffNode(const Tile& nodeCoords, Object::ID objectID);

   /**
    * \brief Set node (on the given tile) occupied
    *
    * \param[in] nodeCoords Tile on the map
    * \param[in] objectID Object that occupies this node/tile
    */
   void
   SetNodeOccupied(const Tile& nodeCoords, Object::ID objectID);

   /**
    * \brief Set node (on the given tile) freed
    *
    * \param[in] nodeCoords Tile on the map
    * \param[in] objectID Object that no longer occupies this node/tile
    */
   void
   SetNodeFreed(const Tile& nodeCoords, Object::ID objectID);

   void
   ClearPerFrameData();

   const std::unordered_set< Tile, TileHash >&
   GetNodesModifiedLastFrame() const;

 private:
   bool initialized_ = false;
   int32_t gridWidth_ = 0;
   int32_t gridHeight_ = 0;
   uint32_t tileSize_ = 32U;
   glm::ivec2 levelSize_ = {};
   uint32_t searchGeneration_ = 0U;
   std::vector< Node > nodes_;
   std::unordered_set< Tile, TileHash > nodesModifiedLastFrame_ = {};
   Level* levelHandle_ = nullptr;
};

} // namespace looper