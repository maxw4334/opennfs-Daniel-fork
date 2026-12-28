#pragma once
#include <filesystem>
#include <cstdint>
#include <map>
#include <string>
#include <vector>
#include "../../Entities/Car.h"

namespace LibOpenNFS::NFS4::PS1 {
    // PlayStation High Stakes keeps a car in up to three archives: zzzdiab.viv, zzzdiabh.viv (close up, with a cabin) and
    // zzzdiabs.viv (far away). name is "diab"; the most detailed one there is gets loaded.
    // Files of an archive (BIGF, or the smaller C0FB kind), with their names in lower case.
    std::map<std::string, std::vector<std::uint8_t>> ReadArchive(std::filesystem::path const &path);
    std::filesystem::path CarArchive(std::filesystem::path const &disc, std::string const &name);
    Car LoadCar(std::filesystem::path const &disc, std::string const &name);
}
