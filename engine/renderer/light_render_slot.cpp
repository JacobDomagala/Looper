#include "light_render_slot.hpp"
#include "renderer.hpp"
#include "vertex.hpp"

#include <array>
#include <cmath>
#include <utility>

namespace looper::renderer {
namespace {

[[nodiscard]] bool
LightSlotMaterialSame(const LightingMaterial& a, const LightingMaterial& b)
{
   return a.emissionColor == b.emissionColor && a.emissionStrength == b.emissionStrength
          && a.opacity == b.opacity && a.receivesLight == b.receivesLight
          && a.hideSprite == b.hideSprite && a.emitterMode == b.emitterMode
          && a.onDuration == b.onDuration && a.offDuration == b.offDuration
          && a.fadeDuration == b.fadeDuration && a.phaseOffset == b.phaseOffset
          && a.minIntensity == b.minIntensity && a.pulseSpeed == b.pulseSpeed
          && a.coneAngle == b.coneAngle && a.coneSoftness == b.coneSoftness
          && a.coneDirection == b.coneDirection && a.rotationMode == b.rotationMode
          && a.rotationSpeed == b.rotationSpeed && a.sweepAngle == b.sweepAngle
          && a.lightElevation == b.lightElevation && a.lightRadius == b.lightRadius
          && a.ignoreHostOccluder == b.ignoreHostOccluder;
}

[[nodiscard]] glm::mat4
BuildLightModelMatrix(const glm::vec2& position, const glm::vec2& size, float rotationRad)
{
   const float c = std::cos(rotationRad);
   const float s = std::sin(rotationRad);
   const glm::vec2 safeSize = glm::max(size, glm::vec2(1.0f, 1.0f));

   return {
      glm::vec4(c * safeSize.x, s * safeSize.x, 0.0f, 0.0f),
      glm::vec4(-s * safeSize.y, c * safeSize.y, 0.0f, 0.0f),
      glm::vec4(0.0f, 0.0f, 1.0f, 0.0f),
      glm::vec4(position.x, position.y, 0.0f, 1.0f),
   };
}

} // namespace

LightRenderSlot::~LightRenderSlot()
{
   Release();
}

LightRenderSlot::LightRenderSlot(const LightRenderSlot& /*other*/) : LightRenderSlot()
{
}

LightRenderSlot&
LightRenderSlot::operator=(const LightRenderSlot& other)
{
   if (this != &other)
   {
      Release();
      ownerApp_ = ApplicationType::GAME;
      lastPosition_ = {};
      lastSize_ = {};
      lastRotationRad_ = 0.0f;
      lastMaterial_ = {};
      lastLightTime_ = 0.0f;
   }
   return *this;
}

LightRenderSlot::LightRenderSlot(LightRenderSlot&& other) noexcept
   : allocated_(std::exchange(other.allocated_, false)),
     ownerApp_(other.ownerApp_),
     renderInfo_(std::exchange(other.renderInfo_, RenderInfo{.idx = -1, .layer = 0, .layerIdx = -1})),
     lastPosition_(other.lastPosition_),
     lastSize_(other.lastSize_),
     lastRotationRad_(other.lastRotationRad_),
     lastMaterial_(other.lastMaterial_),
     lastLightTime_(other.lastLightTime_)
{
}

LightRenderSlot&
LightRenderSlot::operator=(LightRenderSlot&& other) noexcept
{
   if (this != &other)
   {
      Release();
      allocated_ = std::exchange(other.allocated_, false);
      ownerApp_ = other.ownerApp_;
      renderInfo_ =
         std::exchange(other.renderInfo_, RenderInfo{.idx = -1, .layer = 0, .layerIdx = -1});
      lastPosition_ = other.lastPosition_;
      lastSize_ = other.lastSize_;
      lastRotationRad_ = other.lastRotationRad_;
      lastMaterial_ = other.lastMaterial_;
      lastLightTime_ = other.lastLightTime_;
   }
   return *this;
}

void
LightRenderSlot::Sync(const glm::vec2& worldPosition, const glm::vec2& size, float worldRotationRad,
                      const LightingMaterial& material, float lightTime, bool active)
{
   auto lightMat = SanitizeLighting(material);
   lightMat.opacity = 0.0f;
   lightMat.receivesLight = false;
   lightMat.hideSprite = true;

   if (!active || lightMat.emissionStrength <= 0.0f)
   {
      Release();
      return;
   }

   if (!renderer::IsInitialized())
   {
      return;
   }

   const auto currentApp = renderer::GetCurrentlyBoundType();
   if (allocated_ && ownerApp_ != currentApp)
   {
      Release();
   }

   const glm::vec2 safeSize = glm::max(size, glm::vec2(1.0f, 1.0f));
   const float safeTime = std::isfinite(lightTime) ? lightTime : 0.0f;
   const float safeRotation = std::isfinite(worldRotationRad) ? worldRotationRad : 0.0f;

   if (allocated_ && lastPosition_ == worldPosition && lastSize_ == safeSize
       && lastRotationRad_ == safeRotation && lastLightTime_ == safeTime
       && LightSlotMaterialSame(lastMaterial_, lightMat))
   {
      return;
   }

   const auto modelMat = BuildLightModelMatrix(worldPosition, safeSize, safeRotation);
   constexpr TextureIDs noTextures = {-1, -1, -1, -1};
   constexpr glm::vec4 whiteColor = {1.0f, 1.0f, 1.0f, 1.0f};

   if (!allocated_)
   {
      const std::array< Vertex, VERTICES_PER_SPRITE > vertices = {
         Vertex{
            .position_ = glm::vec3{-0.5f, 0.5f, LAYERS.at(0)},
            .texCoordsDraw_ = glm::vec3{0.0f, 0.0f, 1.0f},
         },
         Vertex{
            .position_ = glm::vec3{0.5f, 0.5f, LAYERS.at(0)},
            .texCoordsDraw_ = glm::vec3{1.0f, 0.0f, 1.0f},
         },
         Vertex{
            .position_ = glm::vec3{0.5f, -0.5f, LAYERS.at(0)},
            .texCoordsDraw_ = glm::vec3{1.0f, 1.0f, 1.0f},
         },
         Vertex{
            .position_ = glm::vec3{-0.5f, -0.5f, LAYERS.at(0)},
            .texCoordsDraw_ = glm::vec3{0.0f, 1.0f, 1.0f},
         },
      };

      renderInfo_ = renderer::MeshLoaded(vertices, noTextures, modelMat, whiteColor, lightMat, {},
                                         safeTime);
      ownerApp_ = currentApp;
      allocated_ = true;
   }
   else
   {
      renderer::SubmitMeshData(static_cast< uint32_t >(renderInfo_.idx), noTextures, modelMat,
                               whiteColor, lightMat, {}, safeTime);
   }

   lastPosition_ = worldPosition;
   lastSize_ = safeSize;
   lastRotationRad_ = safeRotation;
   lastMaterial_ = lightMat;
   lastLightTime_ = safeTime;
}

void
LightRenderSlot::Release()
{
   if (!allocated_)
   {
      return;
   }

   renderer::MeshDeletedForApp(ownerApp_, renderInfo_);
   allocated_ = false;
   renderInfo_ = {.idx = -1, .layer = 0, .layerIdx = -1};
}

} // namespace looper::renderer
