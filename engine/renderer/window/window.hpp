#pragma once

#include "core/config.hpp"
#include "logger.hpp"

#include <fmt/core.h>
#include <glm/glm.hpp>
#include <memory>
#include <sstream>
#include <string>

struct GLFWwindow;

namespace looper::renderer {

// NOLINTNEXTLINE
class Window
{
 public:
   void
   Init(const DisplayConfig& display, const std::string& title);
   void
   Init(const glm::ivec2& size, const std::string& title, bool windowed);
   ~Window();

   void
   ShutDown();

   void MakeFocus();

   [[nodiscard]] glm::ivec2
   GetSize() const
   {
      return size_;
   }

   [[nodiscard]] glm::ivec2
   GetFramebufferSize() const
   {
      return framebufferSize_;
   }

   [[nodiscard]] glm::vec2
   GetContentScale() const
   {
      return contentScale_;
   }

   [[nodiscard]] glm::vec2
   GetFramebufferScale() const
   {
      if (size_.x <= 0 || size_.y <= 0 || framebufferSize_.x <= 0 || framebufferSize_.y <= 0)
      {
         return {1.0f, 1.0f};
      }
      return {static_cast< float >(framebufferSize_.x) / static_cast< float >(size_.x),
              static_cast< float >(framebufferSize_.y) / static_cast< float >(size_.y)};
   }

   void
   OnWindowResize(const glm::ivec2& newSize);

   void
   OnFramebufferResize(const glm::ivec2& newSize);

   // Query GLFW for the latest window/framebuffer sizes and return true if window size changed.
   bool
   SyncSize();

   void
   Start()
   {
      isRunning_ = true;
   }

   // return true if the window is active
   [[nodiscard]] bool
   IsRunning() const
   {
      return isRunning_;
   }

   void
   Resize(const glm::ivec2& newSize);

   void
   SetIcon(const std::string& file);

   void
   Clear();

   // true -> mouse visible and not wrapped
   // false -> mouse is disabled (hidden and wrapped)
   void
   ShowCursor(bool choice);

   // true -> hide OS cursor while over the window (keeps normal cursor coordinates for custom crosshair)
   // false -> restore normal OS cursor
   void
   SetCursorHidden(bool hidden);

   // update and get cursor position <-1, 1>
   // with positive 'y' is up
   [[nodiscard]] glm::vec2
   GetCursorScreenPosition(const glm::mat4& projectionMatrix) const;

   // update and get cursor position <-1, 1>
   // with positive 'y' is down
   [[nodiscard]] glm::vec2
   GetCursorNormalized() const;

   // return current cursor position on window
   [[nodiscard]] glm::vec2
   GetCursor() const;

   GLFWwindow*
   GetWindowHandle()
   {
      return window_;
   }

   explicit operator std::string() const
   {
      return fmt::format("Window title - {} \nWindow dimensions - {}/{}", title_, size_.x, size_.y);
   }

   friend std::ostream&
   operator<<(std::ostream& os, const Window& window)
   {
      os << "Window title - " << window.title_ << "\n Window dimensions - " << window.size_.x << "x"
         << window.size_.y;

      return os;
   }

 private:
   glm::ivec2 size_ = {};
   glm::ivec2 framebufferSize_ = {};
   glm::vec2 contentScale_ = {1.0f, 1.0f};
   GLFWwindow* window_ = nullptr;
   std::string title_ = {};

   // is windows active
   bool isRunning_ = {};

   // NOLINTNEXTLINE
   static inline bool GLFW_INIT = false;
};

} // namespace looper::renderer
