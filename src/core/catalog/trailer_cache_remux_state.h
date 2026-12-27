#pragma once

#include "trailer_cache_remux_input.h"

#include <atomic>
#include <memory>

namespace arachnel::core {

struct TrailerCacheRemuxState {
    ~TrailerCacheRemuxState();
    TrailerRemuxSnapshot snapshot;
    std::atomic_bool cancelled{false};
    qsizetype bytes = 0;
    bool supported = true;
};

// At most one snapshot or worker may reserve memory across all cache instances.
std::shared_ptr<TrailerCacheRemuxState> makeTrailerCacheRemuxState();
bool trailerRemuxWorking();
void captureTrailerRemuxFile(TrailerCacheRemuxState& state, const QString& name, const QByteArray& bytes);

} // namespace arachnel::core
