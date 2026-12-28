#pragma once

#if defined(__linux__)
#include <array>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <unistd.h>

namespace arachnel {

inline bool xcbMissing(const char* error, const char* name)
{
    if (!error)
        return false;
    const std::string expected = std::string(name) + ": cannot open shared object file: No such file or directory";
    return expected == error;
}

// Load only the missing client utility libraries into this process. Do not
// alter LD_LIBRARY_PATH: processes subsequently launched by Arachnel must
// keep the host's normal library search path.
inline bool loadXcbFallbackLibraries(const std::string& directory,
                                     const std::array<const char*, 4>& names)
{
    const std::string cursor = directory + "/" + names.back();
    if (access(cursor.c_str(), R_OK) != 0)
        return false;

    if (dlopen(names.back(), RTLD_NOW | RTLD_GLOBAL))
        return true;
    const char* error = dlerror();
    bool missingUtility = false;
    for (const char* name : names)
        missingUtility = missingUtility || xcbMissing(error, name);
    if (!missingUtility)
        return false;

    for (const char* name : names) {
        if (dlopen(name, RTLD_NOW | RTLD_GLOBAL))
            continue;
        error = dlerror();
        // A broken host library or missing core dependency must not be hidden.
        if (!xcbMissing(error, name))
            return false;
        const std::string fallback = directory + "/" + name;
        if (!dlopen(fallback.c_str(), RTLD_NOW | RTLD_GLOBAL)) {
            std::fprintf(stderr, "Could not load XCB fallback %s: %s\n", name, dlerror());
            return false;
        }
    }
    return true;
}

inline bool loadXcbFallback(const std::string& directory)
{
    constexpr std::array<const char*, 4> names = {"libxcb-util.so.1", "libxcb-image.so.0",
                                                  "libxcb-render-util.so.0", "libxcb-cursor.so.0"};
    return loadXcbFallbackLibraries(directory, names);
}

inline void preparePackagedXcbFallback()
{
    std::array<char, 4096> path{};
    const auto length = readlink("/proc/self/exe", path.data(), path.size() - 1);
    if (length <= 0 || static_cast<size_t>(length) >= path.size() - 1)
        return;
    std::string executable(path.data(), static_cast<size_t>(length));
    const auto slash = executable.rfind('/');
    if (slash != std::string::npos)
        loadXcbFallback(executable.substr(0, slash) + "/../lib/arachnel-xcb-fallback");
}

} // namespace arachnel
#endif
