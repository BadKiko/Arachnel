#include <windows.h>
#include <cstdio>
int main(int argc, char **argv) {
    if (argc != 3) return 2;
    FILE *f = std::fopen(argv[1], "w");
    if (!f) return 3;
    std::fprintf(f, "%lu\n", static_cast<unsigned long>(GetCurrentProcessId()));
    std::fclose(f);
    for (int i = 0; i < 500; ++i) {
        if (FILE *release = std::fopen(argv[2], "r")) {
            std::fclose(release);
            return 23;
        }
        Sleep(20);
    }
    return 4;
}
