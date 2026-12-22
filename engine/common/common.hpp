#pragma once

#include "types.hpp"

#include <glm/glm.hpp>

namespace looper {

// Frame timing and window settings live in assets/config.json (see core/config.hpp).
constexpr glm::ivec2 USE_DEFAULT_SIZE = glm::ivec2{-1, -1};

} // namespace looper