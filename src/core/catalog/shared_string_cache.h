#pragma once

#include <QHash>
#include <QReadWriteLock>
#include <QString>

namespace arachnel::core {

// Shared, not thread_local: MinGW frees thread-local storage before running its destructors.
template<typename Value>
class SharedStringCache
{
public:
    template<typename Compute>
    Value get(const QString& key, Compute compute)
    {
        {
            const QReadLocker locker(&m_lock);
            const auto it = m_values.constFind(key);
            if (it != m_values.cend())
                return it.value();
        }
        const Value value = compute(key);
        const QWriteLocker locker(&m_lock);
        if (m_values.size() < kMaxCached)
            m_values.insert(key, value);
        return value;
    }

private:
    static constexpr int kMaxCached = 8192;
    QReadWriteLock m_lock;
    QHash<QString, Value> m_values;
};

} // namespace arachnel::core
