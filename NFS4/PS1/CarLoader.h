#pragma once
#include <filesystem>
#include <string>
#include "../../Entities/Car.h"

namespace LibOpenNFS::NFS4::PS1 {
    // PlayStation High Stakes keeps a car in up to three archives: zzzdiab.viv, zzzdiabh.viv (close up, with a cabin) and
    // zzzdiabs.viv (far away). name is "diab"; the most detailed one there is gets loaded.
    std::filesystem::path CarArchive(std::filesystem::path const &disc, std::string const &name);
    Car LoadCar(std::filesystem::path const &disc, std::string const &name);
}
