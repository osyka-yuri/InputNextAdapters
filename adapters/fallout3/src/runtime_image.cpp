#include "runtime_image.hpp"

#include "runtime_layout.hpp"

#include <fallout_gamebryo/native_hook_patching.hpp>

#include <Windows.h>

#include <bit>
#include <cstdint>

namespace fallout3_adapter {
bool runtime_image_matches() noexcept {
    const auto* module = GetModuleHandleW(nullptr);
    return std::bit_cast<std::uintptr_t>(module) == addresses::image_base;
}

bool is_executable_code_region(const void* module, CodeRange range) noexcept {
    return fallout_gamebryo::is_executable_code_region(module, range);
}

} // namespace fallout3_adapter
