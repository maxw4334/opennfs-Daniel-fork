#pragma once
#include "../Config.h"
#include "../Physics/Car.h"
#include "PS1StakesCars.h"
#include <NFS4/PS1/CarLoader.h>
#include <filesystem>
#include <fstream>
#include <g3log/g3log.hpp>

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

    // Where a car's engine sounds are. PlayStation cars have their own, unpacked from the disc under the names the PC game uses.
    inline std::filesystem::path EngineSoundFiles(Car const &car) {
        auto const borrowed = HighStakesFiles(car);
        if (car.assetData.tag != NFSVersion::NFS_4_PS1) return borrowed;
        auto const *info = PS1Stakes::FindCar(car.assetPath);
        if (!info) return borrowed;
        auto const archive = std::filesystem::path(RESOURCE_PATH) / "NFS_4_PS1" / ("z" + std::string(info->bank.empty() ? info->id : info->bank) + "eng.viv");
        std::error_code error;
        if (!std::filesystem::is_regular_file(archive, error)) return borrowed; // lorries and the like
        auto const folder = std::filesystem::path(CAR_PATH) / "NFS_4_PS1" / std::string(info->id);
        try {
            if (std::filesystem::is_regular_file(folder / "ocareng.bnk", error)) return folder;
            std::filesystem::create_directories(folder);
            auto const write = [&](char const *name, std::vector<std::uint8_t> const &data) {
                std::ofstream file(folder / name, std::ios::binary);
                if (!file.write(reinterpret_cast<char const *>(data.data()), std::streamsize(data.size()))) throw std::runtime_error("Cannot write " + (folder / name).string());
            };
            auto const files = LibOpenNFS::NFS4::PS1::ReadArchive(archive);
            for (char const *kind : {".ctb", ".ltb", ".bnk"})
                for (auto const &[name, data] : files)
                    if (name.ends_with(kind)) { write((std::string("careng") + kind).c_str(), data); if (std::string_view(kind) == ".bnk") write("ocareng.bnk", data); }
            if (std::filesystem::is_regular_file(folder / "ocareng.bnk", error)) return folder;
        } catch (std::exception const &problem) { LOG(WARNING) << "Engine sounds of " << info->name << ": " << problem.what(); }
        return borrowed;
    }
}
