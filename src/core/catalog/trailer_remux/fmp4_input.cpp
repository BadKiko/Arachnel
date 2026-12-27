#include "fmp4_input.h"

#include <cstddef>
#include <cstring>

namespace arachnel::core::trailer_remux::detail {
// The caller assembles one init segment followed by complete media fragments.
// This accepts only a small, unambiguous subset of the ISO BMFF top-level boxes.
bool fragmented(std::span<const std::uint8_t> bytes, const std::atomic_bool* cancel)
{
    std::size_t at = 0;
    bool ftyp = false, moov = false, awaitingData = false, haveFragment = false;
    while (at < bytes.size()) {
        if (cancel && cancel->load())
            return false;
        if (bytes.size() - at < 8)
            return false;
        auto read32 = [&](std::size_t off) -> std::uint32_t {
            return (std::uint32_t(bytes[off]) << 24) | (std::uint32_t(bytes[off + 1]) << 16) |
                   (std::uint32_t(bytes[off + 2]) << 8) | bytes[off + 3];
        };
        std::uint64_t size = read32(at);
        std::size_t header = 8;
        if (size == 1) {
            if (bytes.size() - at < 16)
                return false;
            size = (std::uint64_t(read32(at + 8)) << 32) | read32(at + 12);
            header = 16;
        }
        if (size < header || size > bytes.size() - at)
            return false;
        const auto* t = bytes.data() + at + 4;
        auto is = [&](const char* name) { return std::memcmp(t, name, 4) == 0; };
        if (is("ftyp")) {
            if (ftyp || moov || at != 0)
                return false;
            ftyp = true;
        } else if (is("moov")) {
            if (!ftyp || moov || haveFragment)
                return false;
            moov = true;
        } else if (is("moof")) {
            if (!moov || awaitingData)
                return false;
            awaitingData = true;
        } else if (is("mdat")) {
            if (!awaitingData || size == header)
                return false;
            awaitingData = false;
            haveFragment = true;
        } else if (awaitingData || (!is("styp") && !is("sidx") && !is("free") && !is("skip"))) {
            return false;
        }
        at += static_cast<std::size_t>(size);
    }
    return ftyp && moov && haveFragment && !awaitingData;
}

} // namespace arachnel::core::trailer_remux::detail
