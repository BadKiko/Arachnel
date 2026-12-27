#pragma once

#include <atomic>
#include <cstdint>
#include <cstddef>
#include <span>
#include <vector>

namespace arachnel::core::trailer_remux {

enum class Error { None, Unavailable, InvalidInput, Unsupported, Incomplete, Cancelled, Failed };

// Each input is a complete, validated, single-track fMP4 byte stream. The caller must
// validate the finite playlist and supply every fragment in order, without discontinuities.
struct Input
{
    std::span<const std::uint8_t> video;
    std::span<const std::uint8_t> audio;
    bool audioExpected = false;
    std::int64_t durationUs = 0;
    std::size_t maxOutputBytes = 160U * 1024U * 1024U;
};

struct Result
{
    Error error = Error::Failed;
    std::vector<std::uint8_t> mp4;
};

// No URI or filesystem input: the caller owns the buffers until this function returns.
// Output is returned only after all tracks and timestamps have passed validation.
Result remux(const Input& input, const std::atomic_bool* cancel = nullptr);

} // namespace arachnel::core::trailer_remux
