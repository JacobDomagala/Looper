#include "sprite.hpp"
#include "application.hpp"
#include "renderer.hpp"
#include "renderer/camera/collision_camera.hpp"
#include "texture.hpp"
#include "utils/file_manager.hpp"
#include "vulkan_common.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <glm/gtx/transform.hpp>
#include <utility>

namespace looper::renderer {

namespace {
std::string
ResolveCompanionMapPath(const std::string& diffuseName, std::string_view folderName,
                        std::string_view titleSuffix, std::string_view lowerSuffix)
{
   const std::filesystem::path diffusePath(diffuseName);
   const auto extension = diffusePath.extension().string();
   const auto stem = diffusePath.stem().string();
   const auto parent = diffusePath.parent_path();

   std::vector< std::string > candidates;
   constexpr std::string_view albedoSuffix = "_Albedo";
   if (stem.ends_with(albedoSuffix))
   {
      const auto baseStem = stem.substr(0, stem.size() - albedoSuffix.size());
      if (parent.filename() == "Albedo")
      {
         candidates.push_back(
            (parent.parent_path() / folderName / (baseStem + std::string{titleSuffix} + extension))
               .generic_string());
      }
      candidates.push_back((parent / (baseStem + std::string{titleSuffix} + extension)).generic_string());
   }
   candidates.push_back((parent / (stem + std::string{titleSuffix} + extension)).generic_string());
   candidates.push_back((parent / (stem + std::string{lowerSuffix} + extension)).generic_string());

   const auto found = std::ranges::find_if(candidates, [](const auto& candidate) {
      return TextureLibrary::HasTexture(candidate) || std::filesystem::exists(IMAGES_DIR / candidate);
   });
   return found != candidates.end() ? *found : std::string{};
}

TextureID
ResolveNormalMapID(const std::string& diffuseName)
{
   const auto candidate = ResolveNormalMapPath(diffuseName);
   if (candidate.empty())
   {
      return -1;
   }
   if (TextureLibrary::HasTexture(candidate)
       || TextureLibrary::GetNumTextures() < MAX_NUM_TEXTURES)
   {
      return TextureLibrary::GetTexture(TextureType::NORMAL_MAP, candidate)->GetID();
   }
   return -1;
}

TextureID
ResolveHeightMapID(const std::string& diffuseName)
{
   const auto candidate = ResolveHeightMapPath(diffuseName);
   if (candidate.empty())
   {
      return -1;
   }
   if (TextureLibrary::HasTexture(candidate)
       || TextureLibrary::GetNumTextures() < MAX_NUM_TEXTURES)
   {
      return TextureLibrary::GetTexture(TextureType::HEIGHT_MAP, candidate)->GetID();
   }
   return -1;
}
} // namespace

std::string
ResolveNormalMapPath(const std::string& diffuseName)
{
   if (TextureLibrary::HasCachedNormalMapPath(diffuseName))
   {
      return TextureLibrary::GetCachedNormalMapPath(diffuseName);
   }

   auto resolved = ResolveCompanionMapPath(diffuseName, "Normal", "_Normal", "_normal");
   TextureLibrary::CacheNormalMapPath(diffuseName, resolved);
   return resolved;
}

std::string
ResolveHeightMapPath(const std::string& diffuseName)
{
   if (TextureLibrary::HasCachedHeightMapPath(diffuseName))
   {
      return TextureLibrary::GetCachedHeightMapPath(diffuseName);
   }

   auto resolved = ResolveCompanionMapPath(diffuseName, "Height", "_Height", "_height");
   TextureLibrary::CacheHeightMapPath(diffuseName, resolved);
   return resolved;
}

void
Sprite::ClearData() const
{
   const auto transformMat = ComputeModelMat();

   renderer::SubmitMeshData(static_cast< uint32_t >(renderInfo_.idx), currentState_.textures_,
                            transformMat, {0.0f, 0.0f, 0.0f, 0.0f});

   renderer::MeshDeleted(renderInfo_);
}


glm::mat4
Sprite::ComputeModelMat() const
{
   const float c = std::cos(currentState_.angle_);
   const float s = std::sin(currentState_.angle_);
   const glm::vec2 effSize = size_ * currentState_.modifiers.scale;

   return {
      glm::vec4(c * effSize.x, s * effSize.x, 0.0f, 0.0f),
      glm::vec4(-s * effSize.y, c * effSize.y, 0.0f, 0.0f),
      glm::vec4(0.0f, 0.0f, 1.0f, 0.0f),
      glm::vec4(currentState_.translateVal_.x, currentState_.translateVal_.y, 0.0f, 1.0f),
   };
}

void
Sprite::ChangeRenderLayer(int32_t newLayer, bool deferBufferUpload)
{
   if (!hasVertices_ || newLayer < 0 || std::cmp_greater_equal(newLayer, NUM_LAYERS)
       || renderInfo_.layer == newLayer)
   {
      return;
   }

   renderer::MeshDeleted(renderInfo_);

   for (auto& vertex : vertices_)
   {
      vertex.position_.z = LAYERS.at(static_cast< uint32_t >(newLayer));
   }

   const auto transformMat = ComputeModelMat();
   const auto oldLayer = renderInfo_.layer;

   renderInfo_ = MeshLoaded(vertices_, currentState_.textures_, transformMat,
                            GetEffectiveRenderColor(), currentState_.lighting,
                            currentState_.sheetFrame_, currentState_.lightTime_,
                            currentState_.blocksFov_);
   changed_ = true;

   if (!deferBufferUpload)
   {
      SetupVertexBuffer(oldLayer);
      SetupVertexBuffer(newLayer);
   }
}

void
Sprite::SetSpriteTextured(const glm::vec2& position, const glm::vec2& size,
                          const std::string& fileName, uint32_t renderLayer)
{
   changed_ = true;

   initialPosition_ = position;
   currentState_.currentPosition_ = position;
   size_ = size;
   initialSize_ = size;

   currentState_.translateVal_ = position;
   currentState_.angle_ = 0.0f;
   currentState_.scaleVal_ = glm::vec2(1.0f, 1.0f);
   currentState_.color_ = glm::vec4(1.0f, 1.0f, 1.0f, 1.0f);
   renderOpacityMultiplier_ = 1.0f;


   /*                          y -1
                                ^
                                |
       x (0) [-0.5f, 0.5f]      |     x (1) [0.5f, 0.5f]
                                |
     -------------------------------------------------------->  x +1
                                |
                                |
        x (3) [-0.5f, -0.5f]    |     x (2) [0.5f, -0.5f]

   */
   vertices_ = {
      renderer::Vertex{
         .position_ = glm::vec3{-0.5f, 0.5f, LAYERS.at(renderLayer)},
         .texCoordsDraw_ = glm::vec3{0.0f, 0.0f, 1.0f},
      },
      renderer::Vertex{
         .position_ = glm::vec3{0.5f, 0.5f, LAYERS.at(renderLayer)},
         .texCoordsDraw_ = glm::vec3{1.0f, 0.0f, 1.0f},
      },
      renderer::Vertex{
         .position_ = glm::vec3(0.5f, -0.5f, LAYERS.at(renderLayer)),
         .texCoordsDraw_ = glm::vec3{1.0f, 1.0f, 1.0f},
      },
      renderer::Vertex{
         .position_ = glm::vec3{-0.5f, -0.5f, LAYERS.at(renderLayer)},
         .texCoordsDraw_ = glm::vec3{0.0f, 1.0f, 1.0f},
      },
   };
   hasVertices_ = true;

   const auto transformMat = ComputeModelMat();
   ComputeBoundingBox(transformMat);

   currentState_.textures_ = {
      TextureLibrary::GetTexture(fileName)->GetID(),
      -1,
      ResolveNormalMapID(fileName),
      ResolveHeightMapID(fileName),
   };


   renderInfo_ = MeshLoaded(vertices_, currentState_.textures_, transformMat,
                            GetEffectiveRenderColor(), currentState_.lighting,
                            currentState_.sheetFrame_, currentState_.lightTime_,
                            currentState_.blocksFov_);
}

void
Sprite::Update(bool isReverse)
{
   if (isReverse)
   {
      if (statesQueue_.GetNumFrames() > 0)
      {
         currentState_ = statesQueue_.GetLastState();
         changed_ = true;
      }
   }
   else
   {
      statesQueue_.PushState(currentState_);
   }
}

void
Sprite::Show()
{
   SetColor({currentState_.color_.x, currentState_.color_.y, currentState_.color_.z, 1.0f});
}

void
Sprite::Hide()
{
   SetColor({currentState_.color_.x, currentState_.color_.y, currentState_.color_.z, 0.0f});
}

void
Sprite::Render()
{
   if (changed_)
   {
      const auto transformMat = ComputeModelMat();
      ComputeBoundingBox(transformMat);

      renderer::SubmitMeshData(static_cast< uint32_t >(renderInfo_.idx), currentState_.textures_,
                               transformMat, GetEffectiveRenderColor(), currentState_.lighting,
                               currentState_.sheetFrame_, currentState_.lightTime_,
                               currentState_.blocksFov_);

      changed_ = false;
   }
}

glm::vec2
Sprite::GetPosition() const
{
   return currentState_.currentPosition_;
}

glm::vec2
Sprite::GetSize() const
{
   return size_;
}

glm::vec2
Sprite::GetEffectiveSize() const
{
   return size_ * currentState_.modifiers.scale;
}

void
Sprite::SetSize(const glm::vec2& newSize)
{
   Scale(newSize);
   changed_ = true;
}

glm::vec2
Sprite::GetOriginalSize() const
{
   return size_;
}

std::string
Sprite::GetTextureName() const
{
   return renderer::TextureLibrary::GetTexture(currentState_.textures_.at(0))->GetName();
}

glm::vec2
Sprite::GetTranslation() const
{
   return currentState_.translateVal_;
}

float
Sprite::GetRotation(RotationType type) const
{
   return type == RotationType::degrees ? glm::degrees(currentState_.angle_) : currentState_.angle_;
}

glm::vec2&
Sprite::GetScale()
{
   return currentState_.scaleVal_;
}

const glm::vec2&
Sprite::GetScale() const
{
   return currentState_.scaleVal_;
}

float&
Sprite::GetUniformScaleValue()
{
   return currentState_.uniformScaleValue_;
}

void
Sprite::SetLightingMaterial(const LightingMaterial& material)
{
   currentState_.lighting = SanitizeLighting(material);
   changed_ = true;
}

const LightingMaterial&
Sprite::GetLightingMaterial() const
{
   return currentState_.lighting;
}

void
Sprite::StepLightTime(float deltaSeconds)
{
   if (renderer::HasDynamicLight(currentState_.lighting) && std::isfinite(deltaSeconds)
       && deltaSeconds != 0.0f)
   {
      currentState_.lightTime_ += deltaSeconds;
      changed_ = true;
   }
}

void
Sprite::ResetLightTime()
{
   if (currentState_.lightTime_ != 0.0f)
   {
      currentState_.lightTime_ = 0.0f;
      changed_ = true;
   }
}

float
Sprite::GetLightTime() const
{
   return currentState_.lightTime_;
}

bool
Sprite::HasDynamicLight() const
{
   return renderer::HasDynamicLight(currentState_.lighting);
}

void
Sprite::SetColor(const glm::vec4& color)
{
   if (currentState_.color_ != color)
   {
      currentState_.color_ = color;
      changed_ = true;
   }
}

void
Sprite::SetRenderOpacityMultiplier(float multiplier)
{
   const float clamped = std::isfinite(multiplier) ? std::clamp(multiplier, 0.0f, 1.0f) : 1.0f;
   if (std::abs(renderOpacityMultiplier_ - clamped) > 1e-4f)
   {
      renderOpacityMultiplier_ = clamped;
      changed_ = true;
   }
}

float
Sprite::GetRenderOpacityMultiplier() const
{
   return renderOpacityMultiplier_;
}

void
Sprite::SetBlocksFov(bool blocks)
{
   if (currentState_.blocksFov_ != blocks)
   {
      currentState_.blocksFov_ = blocks;
      changed_ = true;
   }
}

bool
Sprite::GetBlocksFov() const
{
   return currentState_.blocksFov_;
}

glm::vec4
Sprite::GetEffectiveRenderColor() const
{
   return {currentState_.color_.x, currentState_.color_.y, currentState_.color_.z,
           currentState_.color_.w * renderOpacityMultiplier_};
}

void
Sprite::SetTextureFromFile(const std::string& filePath)
{
   currentState_.textures_.at(0) = renderer::TextureLibrary::GetTexture(filePath)->GetID();
   currentState_.textures_.at(2) = ResolveNormalMapID(filePath);
   currentState_.textures_.at(3) = ResolveHeightMapID(filePath);
   changed_ = true;
}

void
Sprite::SetTranslateValue(const glm::vec2& translateBy)
{
   currentState_.currentPosition_ = initialPosition_ + translateBy;
   currentState_.translateVal_ = currentState_.currentPosition_;

   changed_ = true;
}

void
Sprite::SetInitialPosition(const glm::vec2& globalPosition)
{
   initialPosition_ = globalPosition;
   currentState_.currentPosition_ = globalPosition;
   currentState_.translateVal_ = globalPosition;

   changed_ = true;
}

void
Sprite::SetTextureID(TextureType type, TextureID newID)
{
   switch (type)
   {
      case TextureType::DIFFUSE_MAP: {
         currentState_.textures_.at(0) = newID;
      }
      break;
      case TextureType::MASK_MAP: {
         currentState_.textures_.at(1) = newID;
      }
      break;
      case TextureType::NORMAL_MAP: {
         currentState_.textures_.at(2) = newID;
      }
      break;
      case TextureType::HEIGHT_MAP: {
         currentState_.textures_.at(3) = newID;
      }
      break;
      default: {
      }
   }

   changed_ = true;
}

const renderer::Texture*
Sprite::GetTexture() const
{
   return renderer::TextureLibrary::GetTexture(currentState_.textures_.at(0));
}

void
Sprite::Rotate(float angle, RotationType type)
{
   currentState_.angle_ = type == RotationType::degrees ? glm::radians(angle) : angle;
   currentState_.angle_ =
      glm::clamp(currentState_.angle_, glm::radians(-360.0f), glm::radians(360.0f));

   changed_ = true;
}

void
Sprite::RotateCumulative(float angle, RotationType type)
{
   currentState_.angle_ += type == RotationType::degrees ? glm::radians(angle) : angle;
   currentState_.angle_ =
      glm::clamp(currentState_.angle_, glm::radians(-360.0f), glm::radians(360.0f));

   changed_ = true;
}

void
Sprite::Scale(const glm::vec2& scaleValue)
{
   size_ = scaleValue;
   size_ = glm::clamp(size_, SCALE_RANGE.first, SCALE_RANGE.second);

   changed_ = true;
}

void
Sprite::ScaleCumulative(const glm::vec2& scaleValue)
{
   size_ += scaleValue;
   size_ = glm::clamp(size_, SCALE_RANGE.first, SCALE_RANGE.second);

   changed_ = true;
}

void
Sprite::Translate(const glm::vec2& translateValue)
{
   currentState_.currentPosition_ += translateValue;
   currentState_.translateVal_ += translateValue;

   changed_ = true;
}

void
Sprite::SetModifiers(const Modifiers& mod)
{
   if (currentState_.modifiers.scale != mod.scale)
   {
      currentState_.modifiers = mod;
      changed_ = true;
   }
}

const Sprite::Modifiers&
Sprite::GetModifiers() const
{
   return currentState_.modifiers;
}

void
Sprite::SetSheetFrame(const SpriteSheetFrame& frame)
{
   if (currentState_.sheetFrame_ != frame)
   {
      currentState_.sheetFrame_ = frame;
      changed_ = true;
   }
}

const SpriteSheetFrame&
Sprite::GetSheetFrame() const
{
   return currentState_.sheetFrame_;
}

glm::vec4
Sprite::GetSheetUVRect() const
{
   const auto& frame = currentState_.sheetFrame_;
   if (!frame.IsAtlas() || frame.columns == 0U || frame.rows == 0U)
   {
      return {0.0f, 0.0f, 1.0f, 1.0f};
   }

   const uint32_t totalCells = frame.columns * frame.rows;
   const uint32_t clampedFrame =
      frame.frameIndex < totalCells ? frame.frameIndex : (totalCells - 1U);
   const uint32_t col = clampedFrame % frame.columns;
   const uint32_t row = clampedFrame / frame.columns;
   const float invCols = 1.0f / static_cast< float >(frame.columns);
   const float invRows = 1.0f / static_cast< float >(frame.rows);

   return {
      static_cast< float >(col) * invCols,
      static_cast< float >(row) * invRows,
      static_cast< float >(col + 1U) * invCols,
      static_cast< float >(row + 1U) * invRows,
   };
}

void
Sprite::ScaleUniformly(const float scaleValue)
{
   currentState_.uniformScaleValue_ = scaleValue;
   /*  currentState_.scaleVal_ += glm::vec2(scaleValue, scaleValue);
     currentState_.scaleVal_.x = glm::clamp(currentState_.scaleVal_.x, m_scaleRange.first,
     m_scaleRange.second); currentState_.scaleVal_.y = glm::clamp(currentState_.scaleVal_.y,
     m_scaleRange.first, m_scaleRange.second);*/

   changed_ = true;
}

void
Sprite::ComputeBoundingBox()
{
   if (!hasVertices_)
   {
      return;
   }

   ComputeBoundingBox(ComputeModelMat());
}

void
Sprite::ComputeBoundingBox(const glm::mat4& transformMat)
{
   if (!hasVertices_)
   {
      return;
   }

   boundingBox_.at(1) = transformMat * glm::vec4(vertices_.at(0).position_, 1.0f);
   boundingBox_.at(2) = transformMat * glm::vec4(vertices_.at(3).position_, 1.0f);
   boundingBox_.at(0) = transformMat * glm::vec4(vertices_.at(1).position_, 1.0f);
   boundingBox_.at(3) = transformMat * glm::vec4(vertices_.at(2).position_, 1.0f);
}

void
Sprite::UpdateBoundingBox()
{
   ComputeBoundingBox();
}

SpriteCollisionShape
Sprite::GetCollisionShape() const
{
   if (!hasVertices_)
   {
      return {};
   }

   const Texture* diffuseTexture = GetTexture();
   const AlphaMask* mask =
      (diffuseTexture != nullptr && diffuseTexture->GetAlphaMask().IsValid())
         ? &diffuseTexture->GetAlphaMask()
         : nullptr;

   return {
      .position = currentState_.currentPosition_,
      .size = GetEffectiveSize(),
      .angle = currentState_.angle_,
      .uvRect = GetSheetUVRect(),
      .alpha = currentState_.color_.a,
      .alphaMask = mask,
   };
}

const std::array< glm::vec2, 4 >&
Sprite::GetTransformedRectangle() const
{
   return boundingBox_;
}

bool
Sprite::CheckIfCollidedScreenPosion(const glm::vec3& cameraPosition,
                                    const glm::vec2& globalPosition) const
{
   const renderer::CollisionCamera camera(cameraPosition, this);
   return camera.CheckCollision(globalPosition);
}

} // namespace looper::renderer
