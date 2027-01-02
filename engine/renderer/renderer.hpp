#pragma once

#include "types.hpp"
#include "vulkan_common.hpp"

#include <array>
#include <glm/glm.hpp>
#include <vector>
#include <vulkan/vulkan.h>


struct GLFWwindow;

namespace looper {
class Application;
}

namespace looper::renderer {

struct Vertex;

void
Initialize(GLFWwindow* windowHandle, ApplicationType type);

[[nodiscard]] bool
IsInitialized();

[[nodiscard]] bool
IsAppActive(ApplicationType type);

void
CreateRenderPipeline();

void
Render(Application* app);

void
DrawLine(const glm::vec2& start, const glm::vec2& end);

void
DrawDynamicLine(const glm::vec2& start, const glm::vec2& end);

void
MeshDeleted(const RenderInfo& renderInfo);

void
MeshDeletedForApp(ApplicationType type, const RenderInfo& renderInfo);

[[nodiscard]] RenderInfo
MeshLoaded(const std::array< Vertex, VERTICES_PER_SPRITE >& vertices_in,
           const TextureIDs& textures_in, const glm::mat4& modelMat, const glm::vec4& color,
           const LightingMaterial& material = {}, const SpriteSheetFrame& sheetFrame = {},
           float lightTime = 0.0f, bool blocksFov = false);

void
SubmitMeshData(const uint32_t idx, const TextureIDs& ids, const glm::mat4& modelMat,
               const glm::vec4& color, const LightingMaterial& material = {},
               const SpriteSheetFrame& sheetFrame = {}, float lightTime = 0.0f,
               bool blocksFov = false);

void
SetupVertexBuffer(const int32_t layer);

void
SetAppMarker(ApplicationType type);

RenderData&
GetRenderData();

[[nodiscard]] ApplicationType
GetCurrentlyBoundType();

void
CreateLinePipeline();

void
RecreateQuadPipeline();

void
NotifyFramebufferResized(int32_t width, int32_t height);

void
FreeData(renderer::ApplicationType type, bool destroyPipeline);

void
Shutdown();

void
CreateQuadBuffers();

void
UpdatePerInstanceBuffer();

void
SetupLineData();

void
UpdateLineData(uint32_t startingLine = 0);

void
CreateCommandBuffers(Application* app, uint32_t imageIndex);

void
UpdateDescriptors();

void
UpdateData();

void
WaitForFence(uint32_t frame);

} // namespace looper::renderer
