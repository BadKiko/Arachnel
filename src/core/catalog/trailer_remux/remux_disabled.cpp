#include "remux.h"

namespace arachnel::core::trailer_remux {
Result remux(const Input&, const std::atomic_bool*)
{
    return {Error::Unavailable, {}};
}
} // namespace arachnel::core::trailer_remux
