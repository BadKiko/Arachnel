#include "../src/app/xcb_fallback.h"

#include <dlfcn.h>
#include <link.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cstdlib>
#include <iostream>
#include <string>

int main(int argc, char** argv)
{
    if (argc == 3 && std::string(argv[1]) == "child") {
        const char* path = std::getenv("LD_LIBRARY_PATH");
        return path && std::string(path).find(argv[2]) != std::string::npos ? 1 : 0;
    }
    if (argc != 4)
        return 2;
    constexpr std::array<const char*, 4> names = {"libarachnel-pkg1-util.so.1",
        "libarachnel-pkg1-image.so.0", "libarachnel-pkg1-render.so.0",
        "libarachnel-pkg1-cursor.so.0"};
    const char* before = std::getenv("LD_LIBRARY_PATH");
    const bool hadPath = before != nullptr;
    const std::string original = before ? before : "";
    const bool loaded = arachnel::loadXcbFallbackLibraries(argv[1], names);
    if (loaded != (std::string(argv[2]) == "yes"))
        return 3;
    const char* after = std::getenv("LD_LIBRARY_PATH");
    if (hadPath != (after != nullptr) || (after && original != after))
        return 4;
    if (loaded) {
        void* handle = dlopen(names.back(), RTLD_NOW | RTLD_NOLOAD);
        struct link_map* map = nullptr;
        if (!handle || dlinfo(handle, RTLD_DI_LINKMAP, &map) != 0
            || std::string(map->l_name).find(argv[3]) == std::string::npos)
            return 5;
        std::cout << "selected=" << map->l_name << '\n';
    }
    const pid_t child = fork();
    if (child == 0) {
        execl("/proc/self/exe", "xcb-fallback-test", "child", argv[1], nullptr);
        _exit(127);
    }
    int status = 0;
    if (child < 0 || waitpid(child, &status, 0) != child || !WIFEXITED(status)
        || WEXITSTATUS(status) != 0)
        return 6;
    std::cout << "child environment unchanged\n";
}
