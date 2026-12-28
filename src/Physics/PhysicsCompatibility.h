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
        // NFS III physics reads High Stakes cars (the same CARP fields) and High Stakes roads as well, so any car of either
        // game drives on any of their tracks. High Stakes' own physics needs both from High Stakes.
        bool const nfs3 = model == PhysicsModel::NFS3_PC;
        bool const carMatches = car == NFSVersion::NFS_4 || (nfs3 && (car == NFSVersion::NFS_3 || (car == NFSVersion::NFS_3_PS1 && NFS3HandlingInstalled())));
        if (!carMatches)
            return {false, car == NFSVersion::NFS_3_PS1 ? "PS1 NFS3 cars need PC NFS3 installed for original handling"
                                                        : "Original physics requires an NFS III or High Stakes car"};
        // PS1 NFS3 tracks carry the same virtual road the NFS3 physics drives on.
        bool const trackMatches = track == NFSVersion::NFS_4 || (nfs3 && (track == NFSVersion::NFS_3 || track == NFSVersion::NFS_3_PS1 || track == NFSVersion::NFS_4_PS1));
        if (!trackMatches) return {false, "Original physics requires an NFS III or High Stakes track"};
        return {true, ""};
    }
}
