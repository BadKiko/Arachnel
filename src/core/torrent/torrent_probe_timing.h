#pragma once

#include <QtGlobal>

#include <cstddef>

namespace arachnel::core {

// `now` is monotonic; `step` may wait for at most the supplied number of milliseconds.
template <typename Now, typename Cancelled, typename Step>
bool waitForProbe(qint64 timeoutMs, Now now, Cancelled cancelled, Step step)
{
    const qint64 start = now();
    while (!cancelled()) {
        const qint64 elapsed = now() - start;
        if (timeoutMs <= 0 || elapsed < 0 || elapsed >= timeoutMs)
            return false;
        const int slice = static_cast<int>(qMin<qint64>(100, timeoutMs - elapsed));
        if (step(slice))
            return !cancelled();
    }
    return false;
}

template <typename Counters>
qint64 checkedProbeMetric(const Counters& counters, int metric)
{
    if (metric < 0 || static_cast<std::size_t>(metric) >= static_cast<std::size_t>(counters.size()))
        return -1;
    return static_cast<qint64>(counters[metric]);
}

inline bool probeMissConclusive(qint64 before, qint64 after, bool tracker, bool traffic,
                                bool cancelled)
{
    if (cancelled || before < 0 || after < before)
        return false;
    return after > before || tracker || traffic;
}

} // namespace arachnel::core
