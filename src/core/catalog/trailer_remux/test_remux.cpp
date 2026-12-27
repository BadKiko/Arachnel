#include "remux.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

using namespace arachnel::core::trailer_remux;
namespace fs = std::filesystem;

#ifdef ARACHNEL_REMUX_ENABLED
std::vector<std::uint8_t> load(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    if (!f)
        throw std::runtime_error("cannot open fixture: " + p.string());
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}
void append(std::vector<std::uint8_t>& out, const fs::path& path)
{
    auto in = load(path);
    out.insert(out.end(), in.begin(), in.end());
}
std::vector<std::uint8_t> track(const fs::path& p, int stream, int skip = -1)
{
    auto out = load(p / ("init_" + std::to_string(stream) + ".mp4"));
    const int count = stream == 0 ? 7 : 8;
    for (int i = 0; i < count; ++i) {
        if (i == skip)
            continue;
        append(out, p / ("seg_" + std::to_string(stream) + "_00" + std::to_string(i) + ".m4s"));
    }
    return out;
}
void save(const fs::path& path, const std::vector<std::uint8_t>& bytes)
{
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!out)
        throw std::runtime_error("cannot write test output");
}
#endif

int main()
{
#ifndef ARACHNEL_REMUX_ENABLED
    auto r = remux({});
    if (r.error != Error::Unavailable || !r.mp4.empty())
        return 1;
    std::cout << "disabled: unavailable\n";
#else
    const char* fixture = std::getenv("ARACHNEL_REMUX_FIXTURE_DIR");
    const char* output = std::getenv("ARACHNEL_REMUX_OUTPUT_DIR");
    if (!fixture || !output) {
        std::cerr << "fixture and output directories required\n";
        return 77;
    }
    try {
        auto v = track(fixture, 0), a = track(fixture, 1);
        Input input{v, a, true, 14000000};
        auto both = remux(input);
        if (both.error != Error::None || both.mp4.empty()) {
            std::cerr << "both tracks failed: " << static_cast<int>(both.error) << '\n';
            return 1;
        }
        save(fs::path(output) / "both.mp4", both.mp4);
        Input one{v, {}, false, 14000000};
        auto video = remux(one);
        if (video.error != Error::None || video.mp4.empty()) {
            std::cerr << "video only failed: " << static_cast<int>(video.error) << '\n';
            return 1;
        }
        save(fs::path(output) / "video.mp4", video.mp4);
        Input limited = input;
        limited.maxOutputBytes = 1;
        const auto tooLarge = remux(limited);
        if (tooLarge.error == Error::None || !tooLarge.mp4.empty())
            return 1;
        auto missingVideo = track(fixture, 0, 3);
        auto missingAudio = track(fixture, 1, 3);
        auto missingStart = track(fixture, 0, 0);
        auto missingEnd = track(fixture, 0, 6);
        auto truncated = v;
        truncated.pop_back();
        const std::string url = "file:///outside-cache.mp4";
        std::vector<std::uint8_t> uri(url.begin(), url.end());
        for (auto bad : {Input{missingVideo, a, true, 14000000}, Input{v, missingAudio, true, 14000000},
                         Input{missingStart, a, true, 14000000}, Input{missingEnd, a, true, 14000000},
                         Input{truncated, a, true, 14000000}, Input{uri, {}, false, 14000000},
                         Input{both.mp4, {}, false, 14000000}, Input{v, a, false, 14000000},
                         Input{v, a, true, 10000000}, Input{v, {}, true, 14000000}}) {
            auto result = remux(bad);
            if (result.error == Error::None || !result.mp4.empty())
                return 1;
        }
        std::atomic_bool cancel{true};
        auto stopped = remux(input, &cancel);
        if (stopped.error != Error::Cancelled || !stopped.mp4.empty())
            return 1;
        std::cout << "two tracks, video only, incomplete tracks, malformed input, cancellation: passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
#endif
}
