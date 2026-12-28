#pragma once
#include "../Config.h"
#include "../Physics/Car.h"
#include "PS1StakesCars.h"
#include <filesystem>

namespace OpenNFS {
    // Where a High Stakes car's unpacked PC files are: engine, horn and radio speech. A PlayStation car has those of the
    // PC car it also takes its handling from. Empty for any other car.
    inline std::filesystem::path HighStakesFiles(Car const &car) {
        auto const root = std::filesystem::path(CAR_PATH) / "NFS_4";
        if (car.assetData.tag == NFSVersion::NFS_4) return root / car.Folder();
        if (car.assetData.tag == NFSVersion::NFS_4_PS1)
            if (auto const *info = PS1Stakes::FindCar(car.assetPath)) return root / info->handling;
        return {};
    }
}
