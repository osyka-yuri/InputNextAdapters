#pragma once

#include <stdexcept>

namespace fallout4_adapter::package_probe {

inline void probe_require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error{message};
    }
}

} // namespace fallout4_adapter::package_probe
