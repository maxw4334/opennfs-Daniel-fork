#pragma once
#include <string>
#include "../../Entities/Track.h"

namespace LibOpenNFS::NFS4::PS1 {
    // PlayStation High Stakes: trackBasePath is the disc's files without an extension, ".../ztr00".
    Track LoadTrack(std::string const &trackBasePath, Shared::TrackConditions conditions = {});
}
