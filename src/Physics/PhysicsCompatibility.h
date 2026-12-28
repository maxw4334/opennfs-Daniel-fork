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
    // PlayStation High Stakes cars take theirs from PC High Stakes, or from NFS III.
    inline bool StakesHandlingInstalled() {
        std::error_code ec;
        return std::filesystem::is_directory("../resources/NFS_4/data/cars", ec) || NFS3HandlingInstalled();
    }
    // High Stakes' own physics takes nothing else: the stand-ins for cars the PC game lacks have to be there.
    inline bool StakesCarsInstalled() {
        std::error_code ec;
        std::filesystem::path const cars = "../resources/NFS_4/data/cars";
        return std::filesystem::is_regular_file(cars / "ccor/car.viv", ec) && std::filesystem::is_regular_file(cars / "traffic/sedan4/car.viv", ec);
    }
    inline PhysicsCompatibility CheckPhysicsCompatibility(PhysicsModel model, NFSVersion car, NFSVersion track) {
        if (model == PhysicsModel::BULLET) return {true, ""};
        // NFS III physics reads High Stakes cars (the same CARP fields) and High Stakes roads as well, so any car of either
        // game drives on any of their tracks. High Stakes' own physics needs both from High Stakes.
        bool const nfs3 = model == PhysicsModel::NFS3_PC;
        bool const stakesDisc = !nfs3 && car == NFSVersion::NFS_4_PS1 && track == NFSVersion::NFS_4_PS1 && StakesCarsInstalled();
        bool const carMatches = car == NFSVersion::NFS_4 || stakesDisc || (nfs3 && (car == NFSVersion::NFS_3 || (car == NFSVersion::NFS_3_PS1 && NFS3HandlingInstalled()) ||
                                                                         (car == NFSVersion::NFS_4_PS1 && StakesHandlingInstalled())));
        if (!carMatches)
            return {false, car == NFSVersion::NFS_3_PS1 ? "PS1 NFS3 cars need PC NFS3 installed for original handling"
                           : car == NFSVersion::NFS_4_PS1 ? "PS1 High Stakes cars need PC High Stakes or NFS III installed for original handling"
                                                        : "Original physics requires an NFS III or High Stakes car"};
        // PS1 NFS3 tracks carry the same virtual road the NFS3 physics drives on.
        bool const trackMatches = track == NFSVersion::NFS_4 || stakesDisc || (nfs3 && (track == NFSVersion::NFS_3 || track == NFSVersion::NFS_3_PS1 || track == NFSVersion::NFS_4_PS1));
        if (!trackMatches) return {false, "Original physics requires an NFS III or High Stakes track"};
        return {true, ""};
    }
}
