#include "game_hud.hpp"
#include "renderer/pipeline_builder.hpp"
#include "renderer/renderer.hpp"
#include "renderer/texture.hpp"
#include "utils/file_manager.hpp"

#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <limits>
#include <numbers>
#include <utility>

namespace looper {
namespace {

constexpr const char* HUD_ICON_FONT_FILE = "fa-solid-900.ttf";
constexpr ImWchar HUD_ICON_MIN_FA = 0xe005;
constexpr ImWchar HUD_ICON_MAX_FA = 0xf8ff;
constexpr const char* HUD_ICON_HEART = "\xef\x80\x84";
constexpr const char* HUD_ICON_REWIND = "\xef\x87\x9a";
constexpr const char* HUD_ICON_BACKWARD = "\xef\x81\x89";
constexpr const char* HUD_ICON_CROSSHAIR = "\xef\x81\x9b";
constexpr const char* HUD_ICON_SKULL = "\xef\x95\x8c";

constexpr const char* KESTREL_ICON_TEXTURE = "Relay/Albedo/Kestrel_Albedo.png";
constexpr const char* MASTIFF_ICON_TEXTURE = "Relay/Albedo/Mastiff_Albedo.png";

class ScopedImGuiContext
{
 public:
   explicit ScopedImGuiContext(ImGuiContext* target) : previous_(ImGui::GetCurrentContext())
   {
      if (target != nullptr)
      {
         ImGui::SetCurrentContext(target);
      }
   }

   ~ScopedImGuiContext()
   {
      ImGui::SetCurrentContext(previous_);
   }

   ScopedImGuiContext(const ScopedImGuiContext&) = delete;
   ScopedImGuiContext&
   operator=(const ScopedImGuiContext&) = delete;
   ScopedImGuiContext(ScopedImGuiContext&&) = delete;
   ScopedImGuiContext&
   operator=(ScopedImGuiContext&&) = delete;

 private:
   ImGuiContext* previous_ = nullptr;
};

ImU32
ColorToU32(const ImVec4& col)
{
   return ImGui::ColorConvertFloat4ToU32(col);
}

ImVec4
ChooseHealthBarColor(float fraction)
{
   if (fraction > 0.55f)
   {
      return {0.18f, 0.86f, 0.52f, 1.0f};
   }
   if (fraction > 0.25f)
   {
      return {0.95f, 0.68f, 0.20f, 1.0f};
   }
   return {0.94f, 0.22f, 0.28f, 1.0f};
}

ImVec4
ChooseRewindBarColor(bool rewinding, float rewindFraction)
{
   if (rewinding)
   {
      return {0.48f, 0.94f, 1.0f, 1.0f};
   }
   if (rewindFraction > 0.01f)
   {
      return {0.18f, 0.78f, 0.98f, 1.0f};
   }
   return {0.35f, 0.42f, 0.50f, 0.85f};
}

ImVec4
ChooseAmmoColor(bool reloading, int32_t ammoInMag, float ammoFraction)
{
   if (reloading)
   {
      return {0.98f, 0.72f, 0.22f, 1.0f};
   }
   if (ammoInMag == 0)
   {
      return {0.95f, 0.28f, 0.30f, 1.0f};
   }
   if (ammoFraction <= 0.25f)
   {
      return {0.98f, 0.72f, 0.22f, 1.0f};
   }
   return {0.97f, 0.98f, 1.0f, 1.0f};
}

ImVec4
ChooseWeaponAccentColor(WeaponType weaponType)
{
   if (weaponType == WeaponType::MASTIFF)
   {
      return {1.0f, 0.45f, 0.25f, 1.0f};
   }
   if (weaponType == WeaponType::KESTREL)
   {
      return {0.25f, 0.88f, 0.90f, 1.0f};
   }
   return {0.62f, 0.70f, 0.80f, 1.0f};
}

ImVec4
ChooseCrosshairColor(const GameHudSnapshot& snapshot)
{
   if (!snapshot.alive)
   {
      return {0.62f, 0.68f, 0.76f, 0.70f};
   }
   if (snapshot.rewinding)
   {
      return {0.32f, 0.92f, 1.0f, 0.95f};
   }
   if (snapshot.reloading)
   {
      return {0.98f, 0.74f, 0.24f, 0.92f};
   }
   if (snapshot.weaponType == WeaponType::NONE)
   {
      return {0.86f, 0.90f, 0.96f, 0.88f};
   }
   if (snapshot.ammoInMag == 0)
   {
      return {0.96f, 0.30f, 0.32f, 0.95f};
   }
   if (snapshot.weaponType == WeaponType::MASTIFF)
   {
      return {1.0f, 0.62f, 0.32f, 0.95f};
   }
   return {0.38f, 0.94f, 0.96f, 0.95f};
}

void
DrawOutlinedLine(ImDrawList* drawList, const ImVec2& p0, const ImVec2& p1, ImU32 color,
                 ImU32 outlineColor, float thickness)
{
   drawList->AddLine(p0, p1, outlineColor, thickness + 2.0f);
   drawList->AddLine(p0, p1, color, thickness);
}

void
DrawCrosshair(ImDrawList* drawList, const GameHudSnapshot& snapshot, float scale)
{
   const ImVec2 center = {snapshot.cursorPos.x, snapshot.cursorPos.y};
   const ImU32 color = ColorToU32(ChooseCrosshairColor(snapshot));
   const ImU32 outline = ColorToU32({0.03f, 0.05f, 0.08f, 0.88f});
   const float thickness = std::max(1.6f, 2.0f * scale);

   if (snapshot.weaponType == WeaponType::NONE)
   {
      const float ringRadius = 7.5f * scale;
      drawList->AddCircle(center, ringRadius, outline, 24, thickness + 2.0f);
      drawList->AddCircle(center, ringRadius, color, 24, thickness);
      drawList->AddCircleFilled(center, 2.4f * scale, outline, 12);
      drawList->AddCircleFilled(center, 1.5f * scale, color, 12);
      return;
   }

   const float gap = ComputeCrosshairGap(snapshot.weaponType, snapshot.reloading, scale);
   const float armLen = (snapshot.weaponType == WeaponType::MASTIFF ? 10.5f : 8.0f) * scale;

   DrawOutlinedLine(drawList, {center.x - gap - armLen, center.y}, {center.x - gap, center.y},
                    color, outline, thickness);
   DrawOutlinedLine(drawList, {center.x + gap, center.y}, {center.x + gap + armLen, center.y},
                    color, outline, thickness);
   DrawOutlinedLine(drawList, {center.x, center.y - gap - armLen}, {center.x, center.y - gap},
                    color, outline, thickness);
   DrawOutlinedLine(drawList, {center.x, center.y + gap}, {center.x, center.y + gap + armLen},
                    color, outline, thickness);

   if (snapshot.weaponType == WeaponType::MASTIFF && !snapshot.reloading)
   {
      const float outerRing = gap + (armLen * 0.45f);
      const ImU32 subtleRing = ColorToU32({1.0f, 0.62f, 0.32f, 0.28f});
      drawList->AddCircle(center, outerRing, subtleRing, 28, std::max(1.0f, 1.2f * scale));
   }

   if (snapshot.reloading)
   {
      const float reloadProg = ComputeReloadProgress(snapshot.reloading, snapshot.reloadRemaining,
                                                     snapshot.reloadDuration);
      const float arcRadius = gap + (armLen * 0.55f);
      const float startAngle = -0.5f * std::numbers::pi_v< float >;
      const float endAngle = startAngle + (2.0f * std::numbers::pi_v< float > * reloadProg);

      drawList->AddCircle(center, arcRadius, ColorToU32({0.10f, 0.13f, 0.18f, 0.65f}), 32,
                          thickness + 1.2f);
      if (reloadProg > 0.01f)
      {
         drawList->PathClear();
         drawList->PathArcTo(center, arcRadius, startAngle, endAngle, 28);
         drawList->PathStroke(ColorToU32({0.98f, 0.74f, 0.24f, 0.96f}), 0, thickness + 0.4f);
      }
   }

   drawList->AddCircleFilled(center, 2.5f * scale, outline, 12);
   drawList->AddCircleFilled(center, 1.5f * scale, color, 12);
}

void
DrawCyberpunkRewindOverlay(ImDrawList* drawList, const glm::vec2& displaySize, float intensity,
                           float timeSeconds, float scale)
{
   const float amt = std::clamp(intensity, 0.0f, 1.0f);
   if (amt <= 0.01f)
   {
      return;
   }

   // Full-screen translucent neon chromatic edge frame (cyan left/top, magenta right/bottom).
   const float borderThickness = 5.0f * scale;
   drawList->AddRect({0.0f, 0.0f}, {displaySize.x, displaySize.y},
                     ColorToU32({0.14f, 0.90f, 1.0f, 0.50f * amt}), 0.0f, 0, borderThickness);
   drawList->AddRect({borderThickness, borderThickness},
                     {displaySize.x - borderThickness, displaySize.y - borderThickness},
                     ColorToU32({0.96f, 0.18f, 0.72f, 0.34f * amt}), 0.0f, 0, 2.0f * scale);

   // Animated cyberpunk VHS glitch / smear streaks across the entire viewport.
   constexpr int32_t STREAK_COUNT = 10;
   const float tick = std::floor(timeSeconds * 18.0f);
   for (int32_t i = 0; i < STREAK_COUNT; ++i)
   {
      const auto idx = static_cast< float >(i);
      const float seedA = std::sin(((idx + 1.0f) * 19.37f) + (tick * 3.17f)) * 43758.5453f;
      const float fracY = seedA - std::floor(seedA);
      const float seedB = std::sin(((idx + 3.0f) * 37.91f) + (tick * 5.41f)) * 21341.1973f;
      const float fracX = seedB - std::floor(seedB);

      const float y = fracY * displaySize.y;
      const float h = (1.5f + (3.5f * fracX)) * scale;
      const float x0 = fracX * displaySize.x * 0.45f;
      const float w = displaySize.x * (0.28f + (0.50f * (1.0f - fracY)));
      const ImVec4 col = ((i % 2) == 0) ? ImVec4{0.16f, 0.92f, 1.0f, 0.16f * amt}
                                        : ImVec4{0.98f, 0.18f, 0.72f, 0.13f * amt};
      drawList->AddRectFilled({x0, y}, {std::min(x0 + w, displaySize.x), y + h}, ColorToU32(col));
   }

   // Scrolling cyan VHS tracking wave band across full viewport width.
   const float waveFrac = std::fmod(timeSeconds * 0.55f, 1.0f);
   const float bandY = (1.0f - waveFrac) * displaySize.y;
   const float bandHalfH = 18.0f * scale;
   drawList->AddRectFilled({0.0f, bandY - bandHalfH}, {displaySize.x, bandY + bandHalfH},
                           ColorToU32({0.18f, 0.88f, 1.0f, 0.08f * amt}));
}

void
DrawStyledBar(ImDrawList* drawList, const ImVec2& minPos, const ImVec2& maxPos, float fraction,
              const ImVec4& fillColor, const ImVec4& bgColor, const ImVec4& borderColor,
              float rounding)
{
   const float clamped = std::clamp(fraction, 0.0f, 1.0f);
   drawList->AddRectFilled(minPos, maxPos, ColorToU32(bgColor), rounding);
   if (clamped > 0.001f)
   {
      const float fillMaxX = minPos.x + ((maxPos.x - minPos.x) * clamped);
      drawList->AddRectFilled(minPos, {fillMaxX, maxPos.y}, ColorToU32(fillColor), rounding);
   }
   drawList->AddRect(minPos, maxPos, ColorToU32(borderColor), rounding, 0, 1.0f);
}

void
DrawAmmoPips(ImDrawList* drawList, const ImVec2& origin, float totalWidth, float height,
             int32_t ammoInMag, int32_t magSize, const ImVec4& filledColor)
{
   if (magSize <= 0)
   {
      return;
   }

   const float gap = (magSize > 16) ? 2.5f : 4.0f;
   const float pipWidth = std::max(
      2.0f, (totalWidth - (gap * static_cast< float >(magSize - 1))) / static_cast< float >(magSize));
   const ImU32 activeCol = ColorToU32(filledColor);
   const ImU32 emptyCol = ColorToU32({0.14f, 0.17f, 0.22f, 0.85f});

   for (int32_t i = 0; i < magSize; ++i)
   {
      const float x0 = origin.x + (static_cast< float >(i) * (pipWidth + gap));
      const float x1 = std::min(x0 + pipWidth, origin.x + totalWidth);
      drawList->AddRectFilled({x0, origin.y}, {x1, origin.y + height},
                              (i < ammoInMag) ? activeCol : emptyCol, 1.5f);
   }
}

} // namespace

float
ComputeHealthFraction(int32_t hp, int32_t maxHp)
{
   if (maxHp <= 0)
   {
      return 0.0f;
   }
   return std::clamp(static_cast< float >(hp) / static_cast< float >(maxHp), 0.0f, 1.0f);
}

float
ComputeRewindFraction(float rewindSeconds, float maxRewindSeconds)
{
   if (maxRewindSeconds <= 1e-4f)
   {
      return 0.0f;
   }
   return std::clamp(rewindSeconds / maxRewindSeconds, 0.0f, 1.0f);
}

float
ComputeReloadProgress(bool reloading, float reloadRemaining, float reloadDuration)
{
   if (!reloading || reloadDuration <= 1e-4f)
   {
      return 0.0f;
   }
   return std::clamp(1.0f - (reloadRemaining / reloadDuration), 0.0f, 1.0f);
}

bool
IsCursorInsideViewport(const glm::vec2& cursorPos, const glm::vec2& displaySize)
{
   return displaySize.x > 0.0f && displaySize.y > 0.0f && cursorPos.x >= 0.0f && cursorPos.y >= 0.0f
          && cursorPos.x <= displaySize.x && cursorPos.y <= displaySize.y;
}

float
ComputeCrosshairGap(WeaponType weaponType, bool reloading, float scale)
{
   const float safeScale = std::max(scale, 0.25f);
   const float baseGap = (weaponType == WeaponType::MASTIFF) ? 7.5f : 5.5f;
   const float reloadExpand = reloading ? 3.0f : 0.0f;
   return (baseGap + reloadExpand) * safeScale;
}

GameHUD::~GameHUD()
{
   Shutdown();
}

void
GameHUD::Init(float uiScale, float framebufferScale)
{
   if (initialized_)
   {
      Shutdown();
   }

   uiScale_ = std::max(uiScale, 0.5f);
   ImGuiContext* const previousContext = ImGui::GetCurrentContext();
   imguiContext_ = ImGui::CreateContext();
   ImGui::SetCurrentContext(imguiContext_);

   auto& io = ImGui::GetIO();
   io.IniFilename = nullptr;
   io.LogFilename = nullptr;

   ImGui::StyleColorsDark();
   ImGui::GetStyle().ScaleAllSizes(uiScale_);

   CreateResources(uiScale_, framebufferScale);
   CreatePipeline();

   ImGui::SetCurrentContext(previousContext);
   initialized_ = true;
}

void
GameHUD::CreateResources(float uiScale, float framebufferScale)
{
   auto& io = ImGui::GetIO();
   const float clampedFbScale = std::max(framebufferScale, 1.0f);
   const float baseFontSize = std::max(std::round(17.0f * uiScale * clampedFbScale), 10.0f);
   const float largeFontSize = std::max(std::round(28.0f * uiScale * clampedFbScale), 16.0f);
   const float iconFontSize = baseFontSize * 0.82f;

   const auto fontPath = (FONTS_DIR / "Roboto-Medium.ttf").string();
   const auto iconPath = (FONTS_DIR / HUD_ICON_FONT_FILE).string();

   static constexpr std::array< ImWchar, 3 > iconRanges = {HUD_ICON_MIN_FA, HUD_ICON_MAX_FA, 0};

   if (std::filesystem::exists(fontPath))
   {
      regularFont_ = io.Fonts->AddFontFromFileTTF(fontPath.c_str(), baseFontSize);
   }
   else
   {
      regularFont_ = io.Fonts->AddFontDefault();
   }

   if (std::filesystem::exists(iconPath))
   {
      ImFontConfig iconCfg;
      iconCfg.MergeMode = true;
      iconCfg.PixelSnapH = true;
      iconCfg.GlyphMinAdvanceX = iconFontSize;
      io.Fonts->AddFontFromFileTTF(iconPath.c_str(), iconFontSize, &iconCfg, iconRanges.data());
   }

   if (std::filesystem::exists(fontPath))
   {
      largeFont_ = io.Fonts->AddFontFromFileTTF(fontPath.c_str(), largeFontSize);
   }
   else
   {
      largeFont_ = regularFont_;
   }

   io.FontGlobalScale = 1.0f / clampedFbScale;

   unsigned char* fontData = nullptr;
   int32_t texWidth = 0;
   int32_t texHeight = 0;
   io.Fonts->GetTexDataAsRGBA32(&fontData, &texWidth, &texHeight);

   const auto image = renderer::Texture::CreateImage(
      static_cast< uint32_t >(texWidth), static_cast< uint32_t >(texHeight), 1,
      VK_SAMPLE_COUNT_1_BIT, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_TILING_OPTIMAL,
      VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   fontImage_ = image.textureImage_;
   fontAllocation_ = image.allocation_;
   fontView_ = renderer::Texture::CreateImageView(fontImage_, VK_FORMAT_R8G8B8A8_UNORM,
                                                  VK_IMAGE_ASPECT_COLOR_BIT, 1);

   renderer::Texture::TransitionImageLayout(fontImage_, VK_IMAGE_LAYOUT_UNDEFINED,
                                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1);
   renderer::Texture::CopyBufferToImage(fontImage_, static_cast< uint32_t >(texWidth),
                                        static_cast< uint32_t >(texHeight), fontData);
   renderer::Texture::TransitionImageLayout(fontImage_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 1);

   sampler_ = renderer::Texture::CreateSampler();

   const VkDescriptorPoolSize poolSize = {
      .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
      .descriptorCount = 8,
   };
   const VkDescriptorPoolCreateInfo poolInfo = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .pNext = nullptr,
      .flags = 0,
      .maxSets = 8,
      .poolSizeCount = 1,
      .pPoolSizes = &poolSize,
   };
   renderer::vk_check_error(
      vkCreateDescriptorPool(renderer::Data::vk_device, &poolInfo, nullptr, &descriptorPool_),
      "GameHUD: vkCreateDescriptorPool failed!");

   const VkDescriptorSetLayoutBinding layoutBinding = {
      .binding = 0,
      .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
      .descriptorCount = 1,
      .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
      .pImmutableSamplers = nullptr,
   };
   const VkDescriptorSetLayoutCreateInfo layoutInfo = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .pNext = nullptr,
      .flags = 0,
      .bindingCount = 1,
      .pBindings = &layoutBinding,
   };
   renderer::vk_check_error(vkCreateDescriptorSetLayout(renderer::Data::vk_device, &layoutInfo,
                                                        nullptr, &descriptorSetLayout_),
                            "GameHUD: vkCreateDescriptorSetLayout failed!");

   const VkDescriptorSetAllocateInfo allocInfo = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .pNext = nullptr,
      .descriptorPool = descriptorPool_,
      .descriptorSetCount = 1,
      .pSetLayouts = &descriptorSetLayout_,
   };
   renderer::vk_check_error(
      vkAllocateDescriptorSets(renderer::Data::vk_device, &allocInfo, &fontDescriptorSet_),
      "GameHUD: vkAllocateDescriptorSets failed for font!");

   const VkDescriptorImageInfo imageInfo = {
      .sampler = sampler_,
      .imageView = fontView_,
      .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
   };
   const VkWriteDescriptorSet writeSet = {
      .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
      .pNext = nullptr,
      .dstSet = fontDescriptorSet_,
      .dstBinding = 0,
      .dstArrayElement = 0,
      .descriptorCount = 1,
      .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
      .pImageInfo = &imageInfo,
      .pBufferInfo = nullptr,
      .pTexelBufferView = nullptr,
   };
   vkUpdateDescriptorSets(renderer::Data::vk_device, 1, &writeSet, 0, nullptr);
}

void
GameHUD::CreatePipeline()
{
   const auto& renderData = renderer::Data::renderData_.at(renderer::GetCurrentlyBoundType());

   const VkPushConstantRange pushConstantRange = {
      .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
      .offset = 0,
      .size = sizeof(renderer::PushConstBlock),
   };
   const VkPipelineLayoutCreateInfo pipelineLayoutInfo = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .pNext = nullptr,
      .flags = 0,
      .setLayoutCount = 1,
      .pSetLayouts = &descriptorSetLayout_,
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &pushConstantRange,
   };
   renderer::vk_check_error(vkCreatePipelineLayout(renderer::Data::vk_device, &pipelineLayoutInfo,
                                                   nullptr, &pipelineLayout_),
                            "GameHUD: vkCreatePipelineLayout failed!");

   const VkVertexInputBindingDescription vertexBinding = {
      .binding = 0,
      .stride = sizeof(ImDrawVert),
      .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
   };
   const std::array< VkVertexInputAttributeDescription, 3 > vertexAttributes = {{
      {.location = 0,
       .binding = 0,
       .format = VK_FORMAT_R32G32_SFLOAT,
       .offset = offsetof(ImDrawVert, pos)},
      {.location = 1,
       .binding = 0,
       .format = VK_FORMAT_R32G32_SFLOAT,
       .offset = offsetof(ImDrawVert, uv)},
      {.location = 2,
       .binding = 0,
       .format = VK_FORMAT_R8G8B8A8_UNORM,
       .offset = offsetof(ImDrawVert, col)},
   }};

   pipeline_ = renderer::GraphicsPipelineBuilder()
                  .SetShaders("ui.vert.spv", "ui.frag.spv")
                  .SetVertexInput(vertexBinding, vertexAttributes)
                  .SetTopology(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
                  .SetRasterizer(VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE)
                  .SetMultisampling(renderer::Data::msaaSamples)
                  .SetDepthTest(false, false, VK_COMPARE_OP_ALWAYS)
                  .SetAlphaBlend(VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                 VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_FACTOR_ZERO)
                  .SetColorFormat(renderData.swapChainImageFormat)
                  .SetDepthFormat(renderData.depthImageFormat)
                  .SetLayout(pipelineLayout_)
                  .Build(renderer::Data::vk_device, renderData.pipelineCache);
}

VkDescriptorSet
GameHUD::RegisterTextureDescriptor(const std::string& textureName)
{
   if (descriptorPool_ == VK_NULL_HANDLE || descriptorSetLayout_ == VK_NULL_HANDLE
       || !std::filesystem::exists(IMAGES_DIR / textureName))
   {
      return VK_NULL_HANDLE;
   }

   const auto* texture = renderer::TextureLibrary::GetTexture(textureName);
   if (texture == nullptr)
   {
      return VK_NULL_HANDLE;
   }

   const auto [imageView, texSampler] = texture->GetImageViewAndSampler();
   if (imageView == VK_NULL_HANDLE || texSampler == VK_NULL_HANDLE)
   {
      return VK_NULL_HANDLE;
   }

   VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
   const VkDescriptorSetAllocateInfo allocInfo = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .pNext = nullptr,
      .descriptorPool = descriptorPool_,
      .descriptorSetCount = 1,
      .pSetLayouts = &descriptorSetLayout_,
   };
   if (vkAllocateDescriptorSets(renderer::Data::vk_device, &allocInfo, &descriptorSet) != VK_SUCCESS)
   {
      return VK_NULL_HANDLE;
   }

   const VkDescriptorImageInfo imageInfo = {
      .sampler = texSampler,
      .imageView = imageView,
      .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
   };
   const VkWriteDescriptorSet writeSet = {
      .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
      .pNext = nullptr,
      .dstSet = descriptorSet,
      .dstBinding = 0,
      .dstArrayElement = 0,
      .descriptorCount = 1,
      .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
      .pImageInfo = &imageInfo,
      .pBufferInfo = nullptr,
      .pTexelBufferView = nullptr,
   };
   vkUpdateDescriptorSets(renderer::Data::vk_device, 1, &writeSet, 0, nullptr);
   return descriptorSet;
}

void
GameHUD::RefreshWeaponIcons()
{
   if (!initialized_)
   {
      return;
   }

   if (kestrelDescriptorSet_ == VK_NULL_HANDLE)
   {
      kestrelDescriptorSet_ = RegisterTextureDescriptor(KESTREL_ICON_TEXTURE);
   }
   if (mastiffDescriptorSet_ == VK_NULL_HANDLE)
   {
      mastiffDescriptorSet_ = RegisterTextureDescriptor(MASTIFF_ICON_TEXTURE);
   }
}

void
GameHUD::BuildFrame(const glm::vec2& displaySize, const glm::vec2& framebufferScale,
                    const GameHudSnapshot& snapshot)
{
   if (!initialized_ || imguiContext_ == nullptr || displaySize.x <= 1.0f || displaySize.y <= 1.0f)
   {
      hasDrawData_ = false;
      return;
   }

   const ScopedImGuiContext guard(imguiContext_);

   auto& io = ImGui::GetIO();
   io.DisplaySize = {displaySize.x, displaySize.y};
   io.DisplayFramebufferScale = {std::max(framebufferScale.x, 1.0f),
                                 std::max(framebufferScale.y, 1.0f)};
   io.DeltaTime = 1.0f / 60.0f;
   if (profilerState_.open)
   {
      io.MousePos = {snapshot.cursorPos.x, snapshot.cursorPos.y};
      io.MouseDown[0] = snapshot.leftMouseDown;
      io.MouseWheel = snapshot.mouseWheelDelta;
   }
   else
   {
      io.MousePos = {-std::numeric_limits< float >::max(), -std::numeric_limits< float >::max()};
      io.MouseDown[0] = false;
      io.MouseWheel = 0.0f;
   }

   ImGui::NewFrame();

   const float scale = uiScale_;
   const float margin = 20.0f * scale;
   const float pad = 14.0f * scale;
   const float rounding = 8.0f * scale;

   const ImVec4 panelBg = {0.05f, 0.07f, 0.11f, 0.82f};
   const ImVec4 panelBorder =
      snapshot.rewinding ? ImVec4{0.22f, 0.88f, 1.0f, 0.85f} : ImVec4{0.24f, 0.31f, 0.42f, 0.65f};
   const ImVec4 barBg = {0.10f, 0.13f, 0.18f, 0.92f};
   const ImVec4 barBorder = {0.25f, 0.32f, 0.44f, 0.70f};
   const ImVec4 mutedText = {0.62f, 0.70f, 0.80f, 0.92f};

   ImDrawList* const bgDraw = ImGui::GetBackgroundDrawList();

   // Full-screen cyberpunk rewind glitch/smear overlay while rewinding time.
   const float overlayIntensity =
      snapshot.rewinding ? std::max(snapshot.rewindEffectIntensity, 0.85f)
                         : snapshot.rewindEffectIntensity;
   if (overlayIntensity > 0.01f)
   {
      DrawCyberpunkRewindOverlay(bgDraw, displaySize, overlayIntensity, snapshot.rewindEffectTime,
                                 scale);
   }

   const auto hudFlags = static_cast< ImGuiWindowFlags >(
      static_cast< uint32_t >(ImGuiWindowFlags_NoDecoration)
      | static_cast< uint32_t >(ImGuiWindowFlags_NoInputs)
      | static_cast< uint32_t >(ImGuiWindowFlags_NoNav)
      | static_cast< uint32_t >(ImGuiWindowFlags_NoMove)
      | static_cast< uint32_t >(ImGuiWindowFlags_NoSavedSettings)
      | static_cast< uint32_t >(ImGuiWindowFlags_NoBringToFrontOnFocus)
      | static_cast< uint32_t >(ImGuiWindowFlags_NoBackground));

   ImGui::SetNextWindowPos({0.0f, 0.0f});
   ImGui::SetNextWindowSize({displaySize.x, displaySize.y});
   ImGui::Begin("##LooperGameHUD", nullptr, hudFlags);

   ImDrawList* const draw = ImGui::GetWindowDrawList();

   // 1. Bottom-left card: Health & Time Rewind resource bars.
   {
      const float cardWidth = 310.0f * scale;
      const float cardHeight = 128.0f * scale;
      const ImVec2 cardMin = {margin, displaySize.y - margin - cardHeight};
      const ImVec2 cardMax = {cardMin.x + cardWidth, cardMin.y + cardHeight};

      draw->AddRectFilled(cardMin, cardMax, ColorToU32(panelBg), rounding);
      draw->AddRect(cardMin, cardMax, ColorToU32(panelBorder), rounding, 0, 1.5f);

      const float hpFraction = ComputeHealthFraction(snapshot.hp, snapshot.maxHp);
      const ImVec4 hpColor = ChooseHealthBarColor(hpFraction);

      ImGui::SetCursorScreenPos({cardMin.x + pad, cardMin.y + (10.0f * scale)});
      ImGui::TextColored(hpColor, "%s  HEALTH", HUD_ICON_HEART);

      const auto hpLabel = fmt::format("{} / {}", snapshot.hp, snapshot.maxHp);
      const float hpTextW = ImGui::CalcTextSize(hpLabel.c_str()).x;
      ImGui::SetCursorScreenPos({cardMax.x - pad - hpTextW, cardMin.y + (10.0f * scale)});
      ImGui::TextColored({0.95f, 0.97f, 1.0f, 1.0f}, "%s", hpLabel.c_str());

      const float barHeight = 14.0f * scale;
      const float hpBarY = cardMin.y + (34.0f * scale);
      DrawStyledBar(draw, {cardMin.x + pad, hpBarY}, {cardMax.x - pad, hpBarY + barHeight},
                    hpFraction, hpColor, barBg, barBorder, 4.0f * scale);

      // Time Rewind resource bar.
      const float rewindFraction =
         ComputeRewindFraction(snapshot.rewindSeconds, snapshot.maxRewindSeconds);
      const ImVec4 rewindColor = ChooseRewindBarColor(snapshot.rewinding, rewindFraction);

      const float rewindLabelY = hpBarY + barHeight + (14.0f * scale);
      ImGui::SetCursorScreenPos({cardMin.x + pad, rewindLabelY});
      ImGui::TextColored(rewindColor, "%s  TIME REWIND", HUD_ICON_REWIND);

      const auto rewindLabel =
         snapshot.rewinding ? fmt::format("REWINDING {:.1f}s", snapshot.rewindSeconds)
                            : fmt::format("{:.1f}s / {:.1f}s", snapshot.rewindSeconds,
                                          snapshot.maxRewindSeconds);
      const float rewindTextW = ImGui::CalcTextSize(rewindLabel.c_str()).x;
      ImGui::SetCursorScreenPos({cardMax.x - pad - rewindTextW, rewindLabelY});
      ImGui::TextColored(snapshot.rewinding ? rewindColor : ImVec4{0.85f, 0.95f, 1.0f, 1.0f}, "%s",
                         rewindLabel.c_str());

      const float rewindBarY = rewindLabelY + (24.0f * scale);
      DrawStyledBar(draw, {cardMin.x + pad, rewindBarY}, {cardMax.x - pad, rewindBarY + barHeight},
                    rewindFraction, rewindColor, barBg, barBorder, 4.0f * scale);

      ImGui::SetCursorScreenPos({cardMin.x + pad, rewindBarY + barHeight + (5.0f * scale)});
      ImGui::TextColored(mutedText, "[Left Ctrl] Rewind  |  [E] Interact / Pickup");
   }

   // 2. Bottom-right card: Equipped weapon asset icon, ammo pips, & reload bar.
   {
      const float cardWidth = 340.0f * scale;
      const float cardHeight = 136.0f * scale;
      const ImVec2 cardMin = {displaySize.x - margin - cardWidth,
                              displaySize.y - margin - cardHeight};
      const ImVec2 cardMax = {cardMin.x + cardWidth, cardMin.y + cardHeight};

      const ImVec4 weaponAccent = ChooseWeaponAccentColor(snapshot.weaponType);

      draw->AddRectFilled(cardMin, cardMax, ColorToU32(panelBg), rounding);
      draw->AddRect(cardMin, cardMax, ColorToU32(panelBorder), rounding, 0, 1.5f);

      const float iconBoxSize = 66.0f * scale;
      const ImVec2 iconPos = {cardMin.x + pad, cardMin.y + (12.0f * scale)};
      draw->AddRectFilled(iconPos, {iconPos.x + iconBoxSize, iconPos.y + iconBoxSize},
                          ColorToU32({0.09f, 0.12f, 0.17f, 0.92f}), 6.0f * scale);
      draw->AddRect(iconPos, {iconPos.x + iconBoxSize, iconPos.y + iconBoxSize},
                    ColorToU32({weaponAccent.x, weaponAccent.y, weaponAccent.z, 0.55f}),
                    6.0f * scale, 0, 1.2f);

      VkDescriptorSet iconDesc = VK_NULL_HANDLE;
      if (snapshot.weaponType == WeaponType::MASTIFF)
      {
         iconDesc = mastiffDescriptorSet_;
      }
      else if (snapshot.weaponType == WeaponType::KESTREL)
      {
         iconDesc = kestrelDescriptorSet_;
      }
      if (iconDesc != VK_NULL_HANDLE)
      {
         const float iconInset = 4.0f * scale;
         ImGui::SetCursorScreenPos({iconPos.x + iconInset, iconPos.y + iconInset});
         ImGui::Image(static_cast< ImTextureID >(iconDesc),
                      {iconBoxSize - (2.0f * iconInset), iconBoxSize - (2.0f * iconInset)});
      }

      const float textX = iconPos.x + iconBoxSize + (12.0f * scale);
      ImGui::SetCursorScreenPos({textX, cardMin.y + (12.0f * scale)});
      ImGui::TextColored(weaponAccent, "%s", snapshot.weaponName.c_str());

      const auto modeTag =
         (snapshot.weaponType == WeaponType::NONE)
            ? std::string{"NO WEAPON"}
            : fmt::format("{} | {}", snapshot.ammoTypeName,
                          (snapshot.fireMode == FireMode::AUTOMATIC) ? "AUTO" : "SEMI");
      const float modeW = ImGui::CalcTextSize(modeTag.c_str()).x;
      ImGui::SetCursorScreenPos({cardMax.x - pad - modeW, cardMin.y + (12.0f * scale)});
      ImGui::TextColored(mutedText, "%s", modeTag.c_str());

      // Large ammo readout or reloading status.
      const float ammoFrac =
         snapshot.magazineSize > 0
            ? static_cast< float >(snapshot.ammoInMag) / static_cast< float >(snapshot.magazineSize)
            : 0.0f;
      const ImVec4 ammoColor =
         ChooseAmmoColor(snapshot.reloading, snapshot.ammoInMag, ammoFrac);

      if (largeFont_ != nullptr)
      {
         ImGui::PushFont(largeFont_);
      }
      ImGui::SetCursorScreenPos({textX, cardMin.y + (36.0f * scale)});
      if (snapshot.weaponType == WeaponType::NONE)
      {
         ImGui::TextColored(mutedText, "UNARMED");
      }
      else if (snapshot.reloading)
      {
         ImGui::TextColored(ammoColor, "RELOADING");
      }
      else if (snapshot.ammoInMag == 0 && snapshot.reserveAmmo == 0)
      {
         ImGui::TextColored({0.95f, 0.28f, 0.30f, 1.0f}, "OUT OF AMMO");
      }
      else
      {
         ImGui::TextColored(ammoColor, "%d", snapshot.ammoInMag);
         ImGui::SameLine(0.0f, 4.0f * scale);
         ImGui::TextColored(mutedText, "/ %d", snapshot.reserveAmmo);
      }
      if (largeFont_ != nullptr)
      {
         ImGui::PopFont();
      }

      // Ammo pips or reload progress bar.
      const float pipsY = cardMin.y + (88.0f * scale);
      const float pipsWidth = cardWidth - (2.0f * pad);
      if (snapshot.weaponType == WeaponType::NONE)
      {
         ImGui::SetCursorScreenPos({cardMin.x + pad, pipsY - (2.0f * scale)});
         ImGui::TextColored(mutedText, "Loot a weapon from fallen enemies [E]");
      }
      else if (snapshot.reloading)
      {
         const float reloadProg = ComputeReloadProgress(
            snapshot.reloading, snapshot.reloadRemaining, snapshot.reloadDuration);
         DrawStyledBar(draw, {cardMin.x + pad, pipsY},
                       {cardMax.x - pad, pipsY + (12.0f * scale)}, reloadProg,
                       {0.98f, 0.72f, 0.22f, 1.0f}, barBg, barBorder, 4.0f * scale);
      }
      else
      {
         DrawAmmoPips(draw, {cardMin.x + pad, pipsY}, pipsWidth, 12.0f * scale, snapshot.ammoInMag,
                      snapshot.magazineSize, ammoColor);
      }

      // Slot selector strip at bottom.
      const float slotsY = pipsY + (18.0f * scale);
      ImGui::SetCursorScreenPos({cardMin.x + pad, slotsY});
      for (size_t i = 0; i < PLAYER_RANGED_WEAPON_SLOTS; ++i)
      {
         const auto& slot = snapshot.weaponSlots.at(i);
         const bool isActive = std::cmp_equal(snapshot.activeWeaponSlot, i)
                               && slot.type != WeaponType::NONE;
         const ImVec4 slotColor = isActive ? ChooseWeaponAccentColor(slot.type) : mutedText;
         const auto slotLabel =
            (slot.type != WeaponType::NONE)
               ? fmt::format("[{}] {} ({})", i + 1U, slot.name, slot.reserveAmmo)
               : fmt::format("[{}] ---", i + 1U);
         if (i > 0U)
         {
            ImGui::SameLine(0.0f, 12.0f * scale);
         }
         ImGui::TextColored(slotColor, "%s", slotLabel.c_str());
      }
      ImGui::SameLine(0.0f, 12.0f * scale);
      ImGui::TextColored(mutedText, "[R]");
   }

   // 3. Top-right pill: Hostiles counter.
   if (snapshot.totalEnemies > 0)
   {
      const auto hostilesText =
         (snapshot.aliveEnemies > 0)
            ? fmt::format("{}  HOSTILES  {} / {}", HUD_ICON_CROSSHAIR, snapshot.aliveEnemies,
                          snapshot.totalEnemies)
            : fmt::format("{}  AREA CLEAR", HUD_ICON_CROSSHAIR);
      const ImVec2 textSize = ImGui::CalcTextSize(hostilesText.c_str());
      const float pillW = textSize.x + (2.0f * pad);
      const float pillH = textSize.y + (16.0f * scale);
      const ImVec2 pillMin = {displaySize.x - margin - pillW, margin};
      const ImVec2 pillMax = {pillMin.x + pillW, pillMin.y + pillH};

      const ImVec4 pillTextCol = (snapshot.aliveEnemies > 0)
                                    ? ImVec4{0.96f, 0.88f, 0.86f, 1.0f}
                                    : ImVec4{0.24f, 0.90f, 0.56f, 1.0f};
      draw->AddRectFilled(pillMin, pillMax, ColorToU32(panelBg), rounding);
      draw->AddRect(pillMin, pillMax, ColorToU32(panelBorder), rounding, 0, 1.5f);
      ImGui::SetCursorScreenPos({pillMin.x + pad, pillMin.y + (8.0f * scale)});
      ImGui::TextColored(pillTextCol, "%s", hostilesText.c_str());
   }

   // 4. Top-center banner while actively rewinding time.
   if (snapshot.rewinding)
   {
      const auto rewindBanner =
         fmt::format("{}  REWINDING TIME   {:.1f}s  {}", HUD_ICON_BACKWARD, snapshot.rewindSeconds,
                     HUD_ICON_REWIND);
      const ImVec2 textSize = ImGui::CalcTextSize(rewindBanner.c_str());
      const float pillW = textSize.x + (2.4f * pad);
      const float pillH = textSize.y + (18.0f * scale);
      const ImVec2 pillMin = {(displaySize.x - pillW) * 0.5f, margin};
      const ImVec2 pillMax = {pillMin.x + pillW, pillMin.y + pillH};

      draw->AddRectFilled(pillMin, pillMax, ColorToU32({0.04f, 0.14f, 0.22f, 0.88f}), rounding);
      draw->AddRect(pillMin, pillMax, ColorToU32({0.25f, 0.90f, 1.0f, 0.95f}), rounding, 0, 2.0f);
      ImGui::SetCursorScreenPos({pillMin.x + (1.2f * pad), pillMin.y + (9.0f * scale)});
      ImGui::TextColored({0.58f, 0.96f, 1.0f, 1.0f}, "%s", rewindBanner.c_str());
   }

   // 5. Center banner when player is down.
   if (!snapshot.alive)
   {
      const bool canRewind = snapshot.rewindSeconds > 0.05f;
      const float boxW = 390.0f * scale;
      const float boxH = (canRewind ? 124.0f : 96.0f) * scale;
      const ImVec2 boxMin = {(displaySize.x - boxW) * 0.5f, (displaySize.y - boxH) * 0.42f};
      const ImVec2 boxMax = {boxMin.x + boxW, boxMin.y + boxH};

      draw->AddRectFilled(boxMin, boxMax, ColorToU32({0.08f, 0.04f, 0.06f, 0.88f}), rounding);
      draw->AddRect(boxMin, boxMax, ColorToU32({0.92f, 0.24f, 0.30f, 0.90f}), rounding, 0, 2.0f);

      const auto title = fmt::format("{}  AGENT DOWN", HUD_ICON_SKULL);
      if (largeFont_ != nullptr)
      {
         ImGui::PushFont(largeFont_);
      }
      const float titleW = ImGui::CalcTextSize(title.c_str()).x;
      ImGui::SetCursorScreenPos({boxMin.x + ((boxW - titleW) * 0.5f), boxMin.y + (16.0f * scale)});
      ImGui::TextColored({0.96f, 0.28f, 0.34f, 1.0f}, "%s", title.c_str());
      if (largeFont_ != nullptr)
      {
         ImGui::PopFont();
      }

      float lineY = boxMin.y + (58.0f * scale);
      if (canRewind)
      {
         const char* rewindHint = "Hold [Left Ctrl] to Rewind Time";
         const float w = ImGui::CalcTextSize(rewindHint).x;
         ImGui::SetCursorScreenPos({boxMin.x + ((boxW - w) * 0.5f), lineY});
         ImGui::TextColored({0.35f, 0.90f, 1.0f, 1.0f}, "%s", rewindHint);
         lineY += 26.0f * scale;
      }

      const char* respawnHint = "Press [Enter] to Respawn";
      const float respawnW = ImGui::CalcTextSize(respawnHint).x;
      ImGui::SetCursorScreenPos({boxMin.x + ((boxW - respawnW) * 0.5f), lineY});
      ImGui::TextColored({0.90f, 0.92f, 0.96f, 0.95f}, "%s", respawnHint);
   }

   ImGui::End();

   if (profilerState_.open)
   {
      RenderProfilerWindow(profilerState_, snapshot.fps, scale, "Game Profiler (F3)");
      wantsCaptureMouse_ = profilerState_.open && io.WantCaptureMouse;
   }
   else
   {
      wantsCaptureMouse_ = false;
   }

   if (snapshot.showCrosshair && !wantsCaptureMouse_)
   {
      DrawCrosshair(ImGui::GetForegroundDrawList(), snapshot, scale);
   }

   ImGui::Render();
   hasDrawData_ = true;
}

void
GameHUD::ToggleProfilerWindow()
{
   profilerState_.open = !profilerState_.open;
   if (!profilerState_.open)
   {
      wantsCaptureMouse_ = false;
   }
}

void
GameHUD::UpdateBuffers()
{
   const ImDrawData* imDrawData = ImGui::GetDrawData();
   if (imDrawData == nullptr || imDrawData->TotalVtxCount <= 0 || imDrawData->TotalIdxCount <= 0)
   {
      return;
   }

   const auto currentFrame = renderer::Data::currentFrame_;

   auto& vertexBuffer = vertexBuffers_.at(currentFrame);
   auto& vertexCapacity = vertexCapacities_.at(currentFrame);
   if (vertexBuffer.buffer_ == VK_NULL_HANDLE || vertexCapacity < imDrawData->TotalVtxCount)
   {
      if (vertexBuffer.buffer_ != VK_NULL_HANDLE)
      {
         vertexBuffer.Unmap();
         vertexBuffer.Destroy();
      }

      const int32_t newCap = std::max< int32_t >((imDrawData->TotalVtxCount * 3) / 2, 2048);
      const VkDeviceSize bytes = static_cast< VkDeviceSize >(newCap) * sizeof(ImDrawVert);
      vertexBuffer = renderer::Buffer::CreateBuffer(
         bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
      vertexCapacity = newCap;
      vertexBuffer.Map();
   }

   auto& indexBuffer = indexBuffers_.at(currentFrame);
   auto& indexCapacity = indexCapacities_.at(currentFrame);
   if (indexBuffer.buffer_ == VK_NULL_HANDLE || indexCapacity < imDrawData->TotalIdxCount)
   {
      if (indexBuffer.buffer_ != VK_NULL_HANDLE)
      {
         indexBuffer.Unmap();
         indexBuffer.Destroy();
      }

      const int32_t newCap = std::max< int32_t >((imDrawData->TotalIdxCount * 3) / 2, 4096);
      const VkDeviceSize bytes = static_cast< VkDeviceSize >(newCap) * sizeof(ImDrawIdx);
      indexBuffer = renderer::Buffer::CreateBuffer(
         bytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
      indexCapacity = newCap;
      indexBuffer.Map();
   }

   auto* vtxDst = static_cast< ImDrawVert* >(vertexBuffer.mappedMemory_);
   auto* idxDst = static_cast< ImDrawIdx* >(indexBuffer.mappedMemory_);

   for (const ImDrawList* cmdList : imDrawData->CmdLists)
   {
      std::memcpy(vtxDst, cmdList->VtxBuffer.Data,
                  static_cast< size_t >(cmdList->VtxBuffer.Size) * sizeof(ImDrawVert));
      std::memcpy(idxDst, cmdList->IdxBuffer.Data,
                  static_cast< size_t >(cmdList->IdxBuffer.Size) * sizeof(ImDrawIdx));
      vtxDst += cmdList->VtxBuffer.Size;
      idxDst += cmdList->IdxBuffer.Size;
   }
}

void
GameHUD::Render(VkCommandBuffer commandBuffer)
{
   if (!initialized_ || !hasDrawData_ || imguiContext_ == nullptr || pipeline_ == VK_NULL_HANDLE)
   {
      return;
   }

   const ScopedImGuiContext guard(imguiContext_);
   const ImDrawData* imDrawData = ImGui::GetDrawData();
   if (imDrawData == nullptr || imDrawData->CmdListsCount <= 0)
   {
      return;
   }

   UpdateBuffers();

   const float fbWidth = imDrawData->DisplaySize.x * imDrawData->FramebufferScale.x;
   const float fbHeight = imDrawData->DisplaySize.y * imDrawData->FramebufferScale.y;
   if (fbWidth <= 0.0f || fbHeight <= 0.0f || imDrawData->DisplaySize.x <= 0.0f
       || imDrawData->DisplaySize.y <= 0.0f)
   {
      return;
   }

   const auto currentFrame = renderer::Data::currentFrame_;
   vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);

   const VkViewport viewport = {
      .x = 0.0f,
      .y = 0.0f,
      .width = fbWidth,
      .height = fbHeight,
      .minDepth = 0.0f,
      .maxDepth = 1.0f,
   };
   vkCmdSetViewport(commandBuffer, 0, 1, &viewport);

   renderer::PushConstBlock pushConst = {};
   pushConst.scale =
      glm::vec2(2.0f / imDrawData->DisplaySize.x, 2.0f / imDrawData->DisplaySize.y);
   pushConst.translate = glm::vec2(-1.0f - (imDrawData->DisplayPos.x * pushConst.scale.x),
                                   -1.0f - (imDrawData->DisplayPos.y * pushConst.scale.y));
   vkCmdPushConstants(commandBuffer, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
                      sizeof(renderer::PushConstBlock), &pushConst);

   const std::array< VkDeviceSize, 1 > offsets = {0};
   vkCmdBindVertexBuffers(commandBuffer, 0, 1, &vertexBuffers_.at(currentFrame).buffer_,
                          offsets.data());
   vkCmdBindIndexBuffer(commandBuffer, indexBuffers_.at(currentFrame).buffer_, 0,
                        VK_INDEX_TYPE_UINT16);

   const ImVec2 clipOff = imDrawData->DisplayPos;
   const ImVec2 clipScale = imDrawData->FramebufferScale;

   int32_t vertexOffset = 0;
   uint32_t indexOffset = 0;
   VkDescriptorSet boundDescriptorSet = VK_NULL_HANDLE;

   for (const ImDrawList* cmdList : imDrawData->CmdLists)
   {
      for (const ImDrawCmd& command : cmdList->CmdBuffer)
      {
         ImVec2 clipMin((command.ClipRect.x - clipOff.x) * clipScale.x,
                        (command.ClipRect.y - clipOff.y) * clipScale.y);
         ImVec2 clipMax((command.ClipRect.z - clipOff.x) * clipScale.x,
                        (command.ClipRect.w - clipOff.y) * clipScale.y);
         clipMin.x = std::clamp(clipMin.x, 0.0f, fbWidth);
         clipMin.y = std::clamp(clipMin.y, 0.0f, fbHeight);
         clipMax.x = std::clamp(clipMax.x, 0.0f, fbWidth);
         clipMax.y = std::clamp(clipMax.y, 0.0f, fbHeight);
         if (clipMax.x <= clipMin.x || clipMax.y <= clipMin.y)
         {
            indexOffset += command.ElemCount;
            continue;
         }

         const VkRect2D scissorRect = {
            .offset = {.x = static_cast< int32_t >(clipMin.x),
                       .y = static_cast< int32_t >(clipMin.y)},
            .extent = {.width = static_cast< uint32_t >(clipMax.x - clipMin.x),
                       .height = static_cast< uint32_t >(clipMax.y - clipMin.y)},
         };
         vkCmdSetScissor(commandBuffer, 0, 1, &scissorRect);

         auto* const targetSet =
            static_cast< VkDescriptorSet >(command.TextureId) != VK_NULL_HANDLE
               ? static_cast< VkDescriptorSet >(command.TextureId)
               : fontDescriptorSet_;
         if (targetSet != boundDescriptorSet)
         {
            vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_,
                                    0, 1, &targetSet, 0, nullptr);
            boundDescriptorSet = targetSet;
         }

         vkCmdDrawIndexed(commandBuffer, command.ElemCount, 1, indexOffset, vertexOffset, 0);
         indexOffset += command.ElemCount;
      }
      vertexOffset += cmdList->VtxBuffer.Size;
   }
}

void
GameHUD::Shutdown()
{
   if (!initialized_ && imguiContext_ == nullptr)
   {
      return;
   }

   if (renderer::Data::vk_device != VK_NULL_HANDLE)
   {
      vkDeviceWaitIdle(renderer::Data::vk_device);

      for (size_t i = 0; i < renderer::MAX_FRAMES_IN_FLIGHT; ++i)
      {
         if (vertexBuffers_.at(i).buffer_ != VK_NULL_HANDLE)
         {
            vertexBuffers_.at(i).Unmap();
            vertexBuffers_.at(i).Destroy();
         }
         if (indexBuffers_.at(i).buffer_ != VK_NULL_HANDLE)
         {
            indexBuffers_.at(i).Unmap();
            indexBuffers_.at(i).Destroy();
         }
         vertexCapacities_.at(i) = 0;
         indexCapacities_.at(i) = 0;
      }

      if (pipeline_ != VK_NULL_HANDLE)
      {
         vkDestroyPipeline(renderer::Data::vk_device, pipeline_, nullptr);
         pipeline_ = VK_NULL_HANDLE;
      }
      if (pipelineLayout_ != VK_NULL_HANDLE)
      {
         vkDestroyPipelineLayout(renderer::Data::vk_device, pipelineLayout_, nullptr);
         pipelineLayout_ = VK_NULL_HANDLE;
      }
      if (descriptorPool_ != VK_NULL_HANDLE)
      {
         vkDestroyDescriptorPool(renderer::Data::vk_device, descriptorPool_, nullptr);
         descriptorPool_ = VK_NULL_HANDLE;
         fontDescriptorSet_ = VK_NULL_HANDLE;
         kestrelDescriptorSet_ = VK_NULL_HANDLE;
         mastiffDescriptorSet_ = VK_NULL_HANDLE;
      }
      if (descriptorSetLayout_ != VK_NULL_HANDLE)
      {
         vkDestroyDescriptorSetLayout(renderer::Data::vk_device, descriptorSetLayout_, nullptr);
         descriptorSetLayout_ = VK_NULL_HANDLE;
      }
      if (sampler_ != VK_NULL_HANDLE)
      {
         vkDestroySampler(renderer::Data::vk_device, sampler_, nullptr);
         sampler_ = VK_NULL_HANDLE;
      }
      if (fontView_ != VK_NULL_HANDLE)
      {
         vkDestroyImageView(renderer::Data::vk_device, fontView_, nullptr);
         fontView_ = VK_NULL_HANDLE;
      }
      if (fontImage_ != VK_NULL_HANDLE && renderer::Data::vk_hAllocator != VK_NULL_HANDLE)
      {
         vmaDestroyImage(renderer::Data::vk_hAllocator, fontImage_, fontAllocation_);
         fontImage_ = VK_NULL_HANDLE;
         fontAllocation_ = VK_NULL_HANDLE;
      }
   }

   if (imguiContext_ != nullptr)
   {
      ImGuiContext* const previousContext = ImGui::GetCurrentContext();
      ImGuiContext* const doomedContext = imguiContext_;
      imguiContext_ = nullptr;
      ImGui::DestroyContext(doomedContext);
      if (previousContext != nullptr && previousContext != doomedContext)
      {
         ImGui::SetCurrentContext(previousContext);
      }
   }

   regularFont_ = nullptr;
   largeFont_ = nullptr;
   hasDrawData_ = false;
   initialized_ = false;
}

} // namespace looper
