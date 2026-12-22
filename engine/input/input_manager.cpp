#include "input_manager.hpp"
#include "event.hpp"
#include "types.hpp"

#include <GLFW/glfw3.h>
#include <algorithm>
#include <functional>
#include <iostream>

namespace looper {

namespace {
template < auto func >
void
BroadcastEvent(const auto& listeners, auto& event)
{
   for (auto* listener : listeners)
   {
      std::invoke(func, listener, event);

      if (event.handled_)
      {
         break;
      }
   }
}
} // namespace

void
// cppcheck-suppress constParameterCallback
InputManager::InternalKeyCallback(GLFWwindow* window, int32_t key, int32_t scancode,
                                  int32_t action, int32_t mods)
{
   Logger::Trace("GLFW key {} {} scan code - {}", action, key, scancode);

   keyMap_[key] = action;
   auto event = KeyEvent{key, scancode, action, mods};

   if (const auto it = listeners_.find(window); it != listeners_.end())
   {
      BroadcastEvent< &InputListener::KeyCallback >(it->second, event);
   }
}

void
// cppcheck-suppress constParameterCallback
InputManager::InternalCharCallback(GLFWwindow* window, uint32_t key)
{
   Logger::Trace("GLFW char {}", key);

   auto event = CharEvent{key};

   if (const auto it = listeners_.find(window); it != listeners_.end())
   {
      BroadcastEvent< &InputListener::CharCallback >(it->second, event);
   }
}

void
// cppcheck-suppress constParameterCallback
InputManager::InternalMouseButtonCallback(GLFWwindow* window, int32_t button, int32_t action,
                                          int32_t mods)
{
   Logger::Trace("GLFW mouse button {} {} {}", button, action, mods);
   mouseButtonMap_[button] = action;

   auto event = MouseButtonEvent{button, action, mods};
   if (const auto it = listeners_.find(window); it != listeners_.end())
   {
      BroadcastEvent< &InputListener::MouseButtonCallback >(it->second, event);
   }
}

void
// cppcheck-suppress constParameterCallback
InputManager::InternalCursorPositionCallback(GLFWwindow* window, double xPos, double yPos)
{
   Logger::Trace("GLFW cursor pos {} {}", xPos, yPos);

   mousePosition_ = glm::vec2(xPos, yPos);
   auto event = CursorPositionEvent{xPos, yPos};

   if (const auto it = listeners_.find(window); it != listeners_.end())
   {
      BroadcastEvent< &InputListener::CursorPositionCallback >(it->second, event);
   }
}

void
// cppcheck-suppress constParameterCallback
InputManager::InternalMouseScrollCallback(GLFWwindow* window, double xOffset, double yOffset)
{
   Logger::Trace("GLFW scroll {} {}", xOffset, yOffset);

   auto event = MouseScrollEvent{xOffset, yOffset};

   if (const auto it = listeners_.find(window); it != listeners_.end())
   {
      BroadcastEvent< &InputListener::MouseScrollCallback >(it->second, event);
   }
}

void
// cppcheck-suppress constParameterCallback
InputManager::InternalWindowFocusCallback(GLFWwindow* window, int32_t focused)
{
   Logger::Trace("GLFW window focus {}", focused);

   auto event = WindowFocusEvent{focused};

   if (const auto it = listeners_.find(window); it != listeners_.end())
   {
      BroadcastEvent< &InputListener::WindowFocusCallback >(it->second, event);
   }
}

void
// cppcheck-suppress constParameterCallback
InputManager::InternalWindowSizeCallback(GLFWwindow* window, int32_t width, int32_t height)
{
   Logger::Trace("GLFW window size {}x{}", width, height);

   auto event = WindowResizeEvent{width, height};

   if (const auto it = listeners_.find(window); it != listeners_.end())
   {
      BroadcastEvent< &InputListener::WindowResizeCallback >(it->second, event);
   }
}

void
// cppcheck-suppress constParameterCallback
InputManager::InternalFramebufferSizeCallback(GLFWwindow* window, int32_t width, int32_t height)
{
   Logger::Trace("GLFW framebuffer size {}x{}", width, height);

   auto event = FramebufferResizeEvent{width, height};

   if (const auto it = listeners_.find(window); it != listeners_.end())
   {
      BroadcastEvent< &InputListener::FramebufferResizeCallback >(it->second, event);
   }
}

void
InputManager::Init(GLFWwindow* mainWindow)
{
   windowHandle_ = mainWindow;

   glfwSetKeyCallback(windowHandle_, InternalKeyCallback);
   glfwSetCharCallback(windowHandle_, InternalCharCallback);
   glfwSetMouseButtonCallback(windowHandle_, InternalMouseButtonCallback);
   glfwSetCursorPosCallback(windowHandle_, InternalCursorPositionCallback);
   glfwSetScrollCallback(windowHandle_, InternalMouseScrollCallback);
   glfwSetWindowFocusCallback(windowHandle_, InternalWindowFocusCallback);
   glfwSetWindowSizeCallback(windowHandle_, InternalWindowSizeCallback);
   glfwSetFramebufferSizeCallback(windowHandle_, InternalFramebufferSizeCallback);
   keyMap_.clear();
}

void
InputManager::RegisterForInput(const GLFWwindow* window, InputListener* listener)
{
   listeners_[window].push_back(listener);
}

void
InputManager::UnregisterFromInput(const GLFWwindow* window, InputListener* listener)
{
   auto& windowListeners = listeners_.at(window);
   auto const foundListener =
      stl::find_if(windowListeners, [listener](const auto& registeredListener) {
         return listener == registeredListener;
      });
   if (foundListener != windowListeners.end())
   {
      windowListeners.erase(foundListener);
   }
   else
   {
      Logger::Debug("Listener not found!");
   }
}

void
InputManager::PollEvents()
{
   glfwPollEvents();
}

bool
InputManager::CheckKeyPressed(int32_t keyKode)
{
   return keyMap_[keyKode];
}

bool
InputManager::CheckButtonPressed(int32_t button)
{
   return mouseButtonMap_[button];
}

glm::vec2
InputManager::GetMousePos()
{
   return mousePosition_;
}

void
InputManager::SetMousePos(const glm::vec2& position)
{
   glfwSetCursorPos(windowHandle_, static_cast< double >(position.x),
                    static_cast< double >(position.y));
}

} // namespace looper
