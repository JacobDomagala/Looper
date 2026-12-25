#include "camera.hpp"
#include "game_object.hpp"

#include <algorithm>
#include <glm/gtx/rotate_vector.hpp>
#include <glm/gtx/transform.hpp>

namespace looper::renderer {

void
Camera::Create(const glm::vec3& position, const glm::ivec2& windowSize, const glm::vec3& lookAt,
               const glm::vec3& upVec, float cameraSpeed, float viewHeight)
{
   position_ = position;
   lookAtDirection_ = lookAt;
   upVector_ = upVec;
   cameraSpeed_ = cameraSpeed;
   zoomScale_ = 0.0f;
   viewHeight_ = viewHeight;
   windowSize_ = windowSize;

   viewMatrix_ = glm::lookAt(position_, position_ + lookAtDirection_, upVector_);
   UpdateProjectionMatrix();
}

void
Camera::Resize(const glm::ivec2& windowSize)
{
   if (windowSize.x <= 0 || windowSize.y <= 0)
   {
      return;
   }

   windowSize_ = windowSize;
   UpdateProjectionMatrix();
}

void
Camera::SetViewHeight(float viewHeight)
{
   viewHeight_ = viewHeight;
   UpdateProjectionMatrix();
}

glm::vec2
Camera::GetViewSize() const
{
   return viewSize_;
}

void
Camera::UpdateProjectionMatrix()
{
   if (windowSize_.x <= 0.0f || windowSize_.y <= 0.0f)
   {
      return;
   }

   if (viewHeight_ > 0.0f)
   {
      const float aspect = windowSize_.x / windowSize_.y;
      viewSize_ = {viewHeight_ * aspect, viewHeight_};
   }
   else
   {
      viewSize_ = windowSize_;
   }

   // NOLINTNEXTLINE top and bottom swapped intentionally
   projectionWithoutZoom_ = glm::ortho(-viewSize_.x / 2.0f, viewSize_.x / 2.0f, viewSize_.y / 2.0f,
                                       -viewSize_.y / 2.0f, nearPlane_, farPlane_);

   const float denom = 2.0f + zoomScale_;
   // NOLINTNEXTLINE top and bottom swapped intentionally
   projectionMatrix_ = glm::ortho(-viewSize_.x / denom, viewSize_.x / denom, viewSize_.y / denom,
                                  -viewSize_.y / denom, nearPlane_, farPlane_);
}

void
Camera::SetLevelSize(const glm::vec2& size)
{
   levelSize_ = size;
}

void
Camera::SetProjection(float left, float right, float top, float bottom)
{
   // NOLINTNEXTLINE top and bottom swapped intentionally
   projectionMatrix_ = glm::ortho(left, right, top, bottom, nearPlane_, farPlane_);
}

void
Camera::SetCameraAtPosition(const glm::vec3& globalPosition)
{
   position_ = globalPosition;
   UpdateViewMatrix();
}

void
Camera::SetCameraAtPosition(const glm::vec2& globalPosition)
{
   SetCameraAtPosition(glm::vec3(globalPosition, 0.0f));
}

void
Camera::Move(const glm::vec3& conventionalVector)
{
   position_ += ConvertToCameraVector(conventionalVector) * cameraSpeed_;

   position_ = glm::vec3(glm::clamp(position_.x, -levelSize_.x, levelSize_.x),
                         glm::clamp(position_.y, -levelSize_.y, levelSize_.y), 0.0f);

   UpdateViewMatrix();
}

void
Camera::Rotate(float angle, bool cumulative)
{
   if (cumulative)
   {
      rotationValue_ += angle;
   }
   else
   {
      upVector_ = glm::rotateZ(upVector_, -rotationValue_);
      UpdateViewMatrix();

      rotationValue_ = angle;
   }

   upVector_ = glm::rotateZ(upVector_, angle);

   UpdateViewMatrix();
}

void
Camera::Zoom(float value)
{
   SetZoomLevel(zoomScale_ + (value * zoomSpeed_));
}

void
Camera::SetZoomLimits(float minZoomOut, float maxZoomIn)
{
   constexpr float safeMinZoom = -1.95f;
   const float clampedMin = std::max(minZoomOut, safeMinZoom);
   const float clampedMax = std::max(maxZoomIn, clampedMin);
   maxZoomOut_ = clampedMin;
   maxZoomIn_ = clampedMax;
   SetZoomLevel(zoomScale_);
}

void
Camera::SetZoomLevel(float zoomScale)
{
   const auto oldZoom = zoomScale_;
   zoomScale_ = glm::clamp(zoomScale, maxZoomOut_, maxZoomIn_);

   if (oldZoom != zoomScale_)
   {
      UpdateProjectionMatrix();
   }
}

void
Camera::ResetZoom()
{
   SetZoomLevel(0.0f);
}

float
Camera::GetZoomLevel() const
{
   return zoomScale_;
}

float
Camera::GetMinZoomOut() const
{
   return maxZoomOut_;
}

float
Camera::GetMaxZoomIn() const
{
   return maxZoomIn_;
}

const glm::mat4&
Camera::GetViewMatrix() const
{
   return viewMatrix_;
}

const glm::mat4&
Camera::GetProjectionMatrix() const
{
   return projectionMatrix_;
}

const glm::vec3&
Camera::GetPosition() const
{
   return position_;
}

float
Camera::GetRotation() const
{
   return rotationValue_;
}

glm::vec3
Camera::ConvertToCameraVector(const glm::vec3& conventionalVector) const
{
   const auto xAxesVector = glm::cross(lookAtDirection_, upVector_);
   const auto yAxesVector = upVector_;

   return conventionalVector.x * xAxesVector + conventionalVector.y * -yAxesVector;
}

void
Camera::UpdateViewMatrix()
{
   viewMatrix_ = glm::lookAt(position_, position_ + lookAtDirection_, upVector_);
}

} // namespace looper::renderer