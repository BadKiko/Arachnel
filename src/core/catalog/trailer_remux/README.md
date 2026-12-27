# Experimental trailer remux module

This standalone module is not connected to `TrailerCache` or the UI. Enabling its build does not change trailer playback. Until a caller is implemented and tested, HLS playback remains unchanged.

The caller supplies immutable in-memory bytes for a single-track fragmented MP4 video and, when present, a single-track fragmented MP4 audio stream, plus the expected VOD duration. Each byte stream must contain one init segment followed by all media fragments in order. The caller must independently verify a finite, complete, supported playlist, choose the correct tracks, reject discontinuities/encryption/byte ranges and ensure buffers remain valid for the call. It must set `audioExpected` based on the verified playlist, not on whether an audio buffer happened to load. This module has no playlist parser, URL parameter, filesystem access or network access: FFmpeg reads only through custom in-memory AVIO; additional FFmpeg I/O opens are denied. It accepts a limited set of top-level fMP4 boxes and H.264 video with optional AAC audio, and requires exact compiled/runtime library versions. On any failure it returns an error with no output bytes; a future caller must keep using the original HLS.

Input bytes total at most 160 MiB and output at most 160 MiB. This is not a cache-budget implementation: both inputs, output and FFmpeg allocations can coexist. The timestamp and gap checks reject some incomplete inputs, but they do not prove all corrupt or missing media is detectable. This function is synchronous; a future integration must run it off the GUI thread, enforce a cache budget, safely publish the output atomically, coordinate cancellation, discard/retry and shutdown, and protect the cache's files against replacement while reading. The call accepts a cancellation flag, but this alone is not lifecycle management.

To build just this module and its tests without configuring the application or fetching dependencies:

```sh
cmake -S src/core/catalog/trailer_remux -B build/trailer-remux -DARACHNEL_ENABLE_TRAILER_REMUX=ON
cmake --build build/trailer-remux -j 1
ARACHNEL_REMUX_FIXTURE_DIR=/path/to/synthetic/separate \
ARACHNEL_REMUX_OUTPUT_DIR=/path/to/scratch ctest --test-dir build/trailer-remux --output-on-failure
```

Linux uses pkg-config for system FFmpeg development packages. For Windows, set `ARACHNEL_FFMPEG_INCLUDE_DIR`, `ARACHNEL_FFMPEG_CONFIG_INCLUDE_DIR`, `ARACHNEL_AVFORMAT_LIBRARY`, `ARACHNEL_AVCODEC_LIBRARY` and `ARACHNEL_AVUTIL_LIBRARY` to matching public headers/configuration and import libraries. The caller must supply the matching runtime DLLs. FFmpeg 6.x (60/60/58) and 7.x (61/61/59) are the only major combinations currently compiled. No dependencies are fetched by this module. With `ARACHNEL_ENABLE_TRAILER_REMUX=OFF`, the standalone library returns `Unavailable` without linking FFmpeg. The root option defaults to OFF; if enabled, it builds the experimental static library but does not link it into the app.

The test fixture is not stored in Git. These tests are not integration tests for cache fallback, playback, audio synchronization, discard, shutdown or races.
