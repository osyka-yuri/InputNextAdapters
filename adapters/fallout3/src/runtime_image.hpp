#pragma once

#include "common/native/byte_patch.hpp"

namespace fallout3_adapter {
using CodeRange = inputnext::adapters::native::ExecutableCodeRange;

[[nodiscard]] bool runtime_image_matches() noexcept;
[[nodiscard]] bool is_executable_code_region(const void* module, CodeRange range) noexcept;
} // namespace fallout3_adapter
