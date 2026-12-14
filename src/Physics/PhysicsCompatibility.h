#pragma once
#include "PhysicsModels.h"
#include <Common/NFSVersion.h>
#include <filesystem>

namespace OpenNFS {
    struct PhysicsCompatibility {
        bool supported;
        char const *reason;
    };
    // PS1 NFS3 cars borrow their handling (carp.txt) from PC NFS3, so they need it installed.
    // Not cached: the first check can run before discs/ has been imported.
    inline bool NFS3HandlingInstalled() {
        std::error_code ec;
        return std::filesystem::is_directory("../resources/NFS_3/gamedata/carmodel", ec);
    }
    inline PhysicsCompatibility CheckPhysicsCompatibility(PhysicsModel model, NFSVersion car, NFSVersion track) {
        if (model == PhysicsModel::BULLET) return {true, ""};
        auto const expected = model == PhysicsModel::NFS3_PC ? NFSVersion::NFS_3 : NFSVersion::NFS_4;
        bool const carMatches = car == expected ||
            (model == PhysicsModel::NFS3_PC && car == NFSVersion::NFS_3_PS1 && NFS3HandlingInstalled());
        if (!carMatches)
            return {false, car == NFSVersion::NFS_3_PS1 ? "PS1 NFS3 cars need PC NFS3 installed for original handling"
                                                        : "Original physics requires a car from the matching game"};
        // PS1 NFS3 tracks carry the same virtual road the NFS3 physics drives on.
        bool const trackMatches = track == expected || (model == PhysicsModel::NFS3_PC && track == NFSVersion::NFS_3_PS1);
        if (!trackMatches) return {false, "Original physics requires a track from the matching game"};
        return {true, ""};
    }
}
