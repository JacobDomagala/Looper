#pragma once

#include "lighting.hpp"
#include "types.hpp"
#include "vulkan_common.hpp"

#include <glm/glm.hpp>

namespace looper::renderer {

// Owns an untextured Layer-0 light-only quad slot in the renderer (for both Radiance Cascades
// scene capture and the direct-light pass). Requires zero textures, skips the visible scene pass,
// no-ops safely when Vulkan is not initialized (headless tests), and releases cleanly on
// disable/move/destruction.
class LightRenderSlot
{
 public:
   LightRenderSlot() = default;
   ~LightRenderSlot();

   // Copying creates a fresh unallocated slot so copies never alias a GPU slot.
   LightRenderSlot(const LightRenderSlot& /*other*/);
   LightRenderSlot&
   operator=(const LightRenderSlot& other);

   LightRenderSlot(LightRenderSlot&& other) noexcept;
   LightRenderSlot&
   operator=(LightRenderSlot&& other) noexcept;

   void
   Sync(const glm::vec2& worldPosition, const glm::vec2& size, float worldRotationRad,
        const LightingMaterial& material, float lightTime, bool active);

   void
   Release();

   [[nodiscard]] bool
   IsAllocated() const
   {
      return allocated_;
   }

   [[nodiscard]] RenderInfo
   GetRenderInfo() const
   {
      return renderInfo_;
   }

 private:
   bool allocated_ = false;
   ApplicationType ownerApp_ = ApplicationType::GAME;
   RenderInfo renderInfo_ = {.idx = -1, .layer = 0, .layerIdx = -1};

   glm::vec2 lastPosition_ = {};
   glm::vec2 lastSize_ = {};
   float lastRotationRad_ = 0.0f;
   LightingMaterial lastMaterial_ = {};
   float lastLightTime_ = 0.0f;
};

} // namespace looper::renderer
