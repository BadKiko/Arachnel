#include "torrent_settings.h"
#include <libtorrent/torrent_flags.hpp>

namespace arachnel::core::torrent_settings {

void applySessionDefaults(lt::session&) {}

void prepareDownloadParams(lt::add_torrent_params& params, bool)
{
    params.trackers.clear();
    params.flags &= ~lt::torrent_flags::auto_managed;
    params.flags &= ~lt::torrent_flags::paused;
}

void tuneActiveDownloadHandle(lt::torrent_handle handle)
{
    if (handle.is_valid())
        handle.resume();
}

void maintainDownloadHandle(lt::torrent_handle, int, int) {}

} // namespace arachnel::core::torrent_settings
