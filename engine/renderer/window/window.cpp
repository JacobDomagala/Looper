#include "window.hpp"
#include "common.hpp"
#include "game.hpp"
#include "logger.hpp"
// #include "RenderCommand.hpp"
#include "utils/assert.hpp"

#include <GLFW/glfw3.h>
#include <algorithm>
#include <functional>
#include <glm/gtc/matrix_transform.hpp>
#include <iterator>
#include <span>

namespace looper::renderer {

namespace {

GLFWmonitor*
SelectMonitor(int32_t monitorIndex)
{
   int32_t monitorCount = 0;
   auto** monitors = glfwGetMonitors(&monitorCount);
   auto* primary = glfwGetPrimaryMonitor();
   if (monitors == nullptr || monitorCount <= 0)
   {
      return primary;
   }

   const std::span< GLFWmonitor* > monitorList(monitors, static_cast< size_t >(monitorCount));
   if (monitorIndex >= 0 && monitorIndex < monitorCount)
   {
      return *std::next(monitorList.begin(), monitorIndex);
   }

   Logger::Warn("Requested monitor {} is out of range (0..{}), using primary monitor", monitorIndex,
                monitorCount - 1);
   return primary;
}

int32_t
SelectRefreshRate(GLFWmonitor* monitor, const glm::ivec2& resolution,
                  std::optional< int32_t > requestedRate, int32_t fallbackRate)
{
   if (requestedRate && *requestedRate > 0)
   {
      return *requestedRate;
   }
   if (monitor == nullptr)
   {
      return fallbackRate;
   }

   int32_t modeCount = 0;
   const auto* modes = glfwGetVideoModes(monitor, &modeCount);
   if (modes == nullptr || modeCount <= 0)
   {
      return fallbackRate;
   }

   int32_t bestRate = 0;
   const std::span< const GLFWvidmode > modeList(modes, static_cast< size_t >(modeCount));
   for (const auto& mode : modeList)
   {
      if (mode.width == resolution.x && mode.height == resolution.y)
      {
         bestRate = std::max(bestRate, mode.refreshRate);
      }
   }

   return bestRate > 0 ? bestRate : fallbackRate;
}

} // namespace

void
Window::Init(const glm::ivec2& size, const std::string& title, bool windowed)
{
   DisplayConfig display = {};
   display.mode = windowed ? WindowMode::Windowed : WindowMode::Fullscreen;
   display.resolution = (size == USE_DEFAULT_SIZE) ? std::nullopt : std::optional< glm::ivec2 >{size};
   display.resizable = windowed;
   Init(display, title);
}

void
Window::Init(const DisplayConfig& display, const std::string& title)
{
   title_ = title;
   isRunning_ = true;

   glfwSetErrorCallback([](int error, const char* description) {
      Logger::Fatal("GLFW Error={}: {}", error, description);
   });

   utils::Assert(glfwInit() == GLFW_TRUE, "GLFW Init failed!");

   auto* monitor = SelectMonitor(display.monitor);
   const auto* desktopMode = monitor != nullptr ? glfwGetVideoMode(monitor) : nullptr;
   const glm::ivec2 nativeSize =
      desktopMode != nullptr ? glm::ivec2{desktopMode->width, desktopMode->height}
                             : glm::ivec2{1920, 1080};

   int32_t monX = 0;
   int32_t monY = 0;
   int32_t workX = 0;
   int32_t workY = 0;
   int32_t workW = nativeSize.x;
   int32_t workH = nativeSize.y;
   if (monitor != nullptr)
   {
      glfwGetMonitorPos(monitor, &monX, &monY);
      glfwGetMonitorWorkarea(monitor, &workX, &workY, &workW, &workH);
   }

   glfwDefaultWindowHints();
   glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
   glfwWindowHint(GLFW_VISIBLE, GLFW_TRUE);

   GLFWmonitor* createMonitor = nullptr;
   bool centerInWorkarea = false;
   bool centerOnMonitor = false;

   switch (display.mode)
   {
      case WindowMode::Borderless: {
         const auto requested = display.resolution.value_or(nativeSize);
         if (monitor != nullptr && desktopMode != nullptr && requested == nativeSize)
         {
            // Windowed full screen: matches desktop video mode so no mode switch occurs,
            // while still covering desktop panels/taskbars cleanly.
            glfwWindowHint(GLFW_RED_BITS, desktopMode->redBits);
            glfwWindowHint(GLFW_GREEN_BITS, desktopMode->greenBits);
            glfwWindowHint(GLFW_BLUE_BITS, desktopMode->blueBits);
            glfwWindowHint(GLFW_REFRESH_RATE, desktopMode->refreshRate);
            glfwWindowHint(GLFW_AUTO_ICONIFY, GLFW_FALSE);
            glfwWindowHint(GLFW_RESIZABLE, GLFW_FALSE);
            size_ = nativeSize;
            createMonitor = monitor;
         }
         else
         {
            glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);
            glfwWindowHint(GLFW_RESIZABLE, GLFW_FALSE);
            size_ = {std::min(requested.x, nativeSize.x), std::min(requested.y, nativeSize.y)};
            centerOnMonitor = true;
         }
         break;
      }
      case WindowMode::Fullscreen: {
         const auto requested = display.resolution.value_or(nativeSize);
         const int32_t fallbackRate =
            desktopMode != nullptr ? desktopMode->refreshRate : GLFW_DONT_CARE;
         const int32_t refreshRate =
            SelectRefreshRate(monitor, requested, display.refreshRate, fallbackRate);
         glfwWindowHint(GLFW_REFRESH_RATE, refreshRate);
         glfwWindowHint(GLFW_RESIZABLE, GLFW_FALSE);
         size_ = requested;
         createMonitor = monitor;
         break;
      }
      case WindowMode::Windowed:
      default: {
         glfwWindowHint(GLFW_DECORATED, GLFW_TRUE);
         glfwWindowHint(GLFW_RESIZABLE, display.resizable ? GLFW_TRUE : GLFW_FALSE);
         if (!display.resolution)
         {
            size_ = {std::max(workW, 320), std::max(workH, 320)};
            if (display.resizable)
            {
               glfwWindowHint(GLFW_MAXIMIZED, GLFW_TRUE);
            }
            else
            {
               centerInWorkarea = true;
            }
         }
         else
         {
            size_ = {std::min(display.resolution->x, std::max(workW, 320)),
                     std::min(display.resolution->y, std::max(workH, 320))};
            centerInWorkarea = true;
         }
         break;
      }
   }

   window_ = glfwCreateWindow(size_.x, size_.y, title.c_str(), createMonitor, nullptr);

   utils::Assert(window_ != nullptr, "Failed to create GLFW window!");

   if (centerInWorkarea && workW > 0 && workH > 0)
   {
      int32_t actualW = size_.x;
      int32_t actualH = size_.y;
      glfwGetWindowSize(window_, &actualW, &actualH);
      const int32_t posX = workX + std::max((workW - actualW) / 2, 0);
      const int32_t posY = workY + std::max((workH - actualH) / 2, 0);
      glfwSetWindowPos(window_, posX, posY);
   }
   else if (centerOnMonitor)
   {
      const int32_t posX = monX + std::max((nativeSize.x - size_.x) / 2, 0);
      const int32_t posY = monY + std::max((nativeSize.y - size_.y) / 2, 0);
      glfwSetWindowPos(window_, posX, posY);
   }

   glfwGetWindowSize(window_, &size_.x, &size_.y);
   glfwGetFramebufferSize(window_, &framebufferSize_.x, &framebufferSize_.y);
   glfwGetWindowContentScale(window_, &contentScale_.x, &contentScale_.y);

   Logger::Info(
      "GLFW Window created! Name:{} Mode:{} Window:{}x{} Framebuffer:{}x{} ContentScale:{:.2f}x{:.2f}",
      title_, WindowModeToString(display.mode), size_.x, size_.y, framebufferSize_.x,
      framebufferSize_.y, contentScale_.x, contentScale_.y);
}

Window::~Window()
{
   if (window_ != nullptr)
   {
      glfwDestroyWindow(window_);
      window_ = nullptr;
   }
}

void
Window::ShutDown()
{
   isRunning_ = false;
}

void
Window::SetIcon([[maybe_unused]] const std::string& file)
{
   GLFWimage image;
   image.width = 16;
   image.height = 16;
   // image.pixels = renderer::TextureLibrary::GetTexture(file)->GetData();

   auto* cursor = glfwCreateCursor(&image, 0, 0);
   glfwSetCursor(window_, cursor);
}

void
Window::Resize(const glm::ivec2& newSize)
{
   glfwSetWindowSize(window_, newSize.x, newSize.y);

   size_ = newSize;
   glfwGetFramebufferSize(window_, &framebufferSize_.x, &framebufferSize_.y);
   glfwGetWindowContentScale(window_, &contentScale_.x, &contentScale_.y);
}

void
Window::OnWindowResize(const glm::ivec2& newSize)
{
   size_ = newSize;
}

void
Window::OnFramebufferResize(const glm::ivec2& newSize)
{
   framebufferSize_ = newSize;
}

bool
Window::SyncSize()
{
   if (window_ == nullptr)
   {
      return false;
   }

   glm::ivec2 currentSize = {};
   glm::ivec2 currentFbSize = {};
   glfwGetWindowSize(window_, &currentSize.x, &currentSize.y);
   glfwGetFramebufferSize(window_, &currentFbSize.x, &currentFbSize.y);

   const bool windowChanged = currentSize != size_;
   size_ = currentSize;
   framebufferSize_ = currentFbSize;
   return windowChanged;
}

void
Window::MakeFocus()
{
   glfwRestoreWindow(window_);
   glfwShowWindow(window_);
   glfwFocusWindow(window_);
}

void
Window::ShowCursor(bool choice)
{
   if (window_ == nullptr)
   {
      return;
   }
   const int mode = choice ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_DISABLED;
   glfwSetInputMode(window_, GLFW_CURSOR, mode);
}

void
Window::SetCursorHidden(bool hidden)
{
   if (window_ == nullptr)
   {
      return;
   }
   const int mode = hidden ? GLFW_CURSOR_HIDDEN : GLFW_CURSOR_NORMAL;
   glfwSetInputMode(window_, GLFW_CURSOR, mode);
}

glm::vec2
Window::GetCursorScreenPosition([[maybe_unused]] const glm::mat4& projectionMatrix) const
{
   auto cursorPos = GetCursor();

   cursorPos -=
      glm::vec2((static_cast< float >(size_.x) / 2.0f), (static_cast< float >(size_.y) / 2.0f));
   // glm::vec2 tmpCursor = projectionMatrix * glm::vec4(cursorPos, 0.0f, 1.0f);

   return cursorPos;
}

glm::vec2
Window::GetCursorNormalized() const
{
   if (size_.x <= 0 || size_.y <= 0)
   {
      return {0.0f, 0.0f};
   }

   auto cursorPos = GetCursor();

   const glm::dvec2 centerOfScreen(static_cast< float >(size_.x) / 2.0f,
                                   static_cast< float >(size_.y) / 2.0f);

   cursorPos -= centerOfScreen;
   cursorPos /= centerOfScreen;

   return cursorPos;
}

glm::vec2
Window::GetCursor() const
{
   if (window_ == nullptr)
   {
      return {0.0f, 0.0f};
   }

   glm::dvec2 cursorPos = {};
   glfwGetCursorPos(window_, &cursorPos.x, &cursorPos.y);

   return cursorPos;
}

} // namespace looper::renderer
