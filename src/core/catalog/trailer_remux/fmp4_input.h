#pragma once

#include <atomic>
#include <cstdint>
#include <span>

namespace arachnel::core::trailer_remux::detail {
bool fragmented(std::span<const std::uint8_t> bytes, const std::atomic_bool* cancel);
}
