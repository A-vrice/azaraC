#pragma once

namespace azaraC {

[[nodiscard]] inline int sourcery_probe_control_divide_by_zero() noexcept {
    int zero = 0;
    return 1 / zero;
}

} // namespace azaraC
