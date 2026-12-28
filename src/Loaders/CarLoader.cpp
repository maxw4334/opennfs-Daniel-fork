#include "CarLoader.h"
#include "../Race/PS1Cars.h"
#include "../Race/PS1StakesCars.h"
#include <filesystem>
#include <map>

#include <NFS2/NFS2Loader.h>
#include <NFS3/NFS3Loader.h>
#include <NFS4/PC/NFS4Loader.h>
#include <NFS4/PS1/CarLoader.h>
/*#include "NFS5/NFS5Loader.h"*/

namespace OpenNFS {
    LibOpenNFS::Car CarLoader::_LoadCarAsset(NFSVersion const nfsVersion, std::string const &carName) {
        std::stringstream carBasePath, carOutPath;
        carBasePath << RESOURCE_PATH << magic_enum::enum_name(nfsVersion);
        carOutPath << CAR_PATH << magic_enum::enum_name(nfsVersion) << "/" << carName;

        switch (nfsVersion) {
        case NFSVersion::NFS_2:
            carBasePath << NFS_2_CAR_PATH << carName;
            return LibOpenNFS::NFS2::Loader<LibOpenNFS::NFS2::PC>::LoadCar(carBasePath.str(), carOutPath.str(), nfsVersion);
        case NFSVersion::NFS_2_SE:
            carBasePath << NFS_2_SE_CAR_PATH << carName;
            return LibOpenNFS::NFS2::Loader<LibOpenNFS::NFS2::PC>::LoadCar(carBasePath.str(), carOutPath.str(), nfsVersion);
        case NFSVersion::NFS_2_PS1:
            carBasePath << "/" << carName;
            return LibOpenNFS::NFS2::Loader<LibOpenNFS::NFS2::PC>::LoadCar(carBasePath.str(), carOutPath.str(), nfsVersion);
        case NFSVersion::NFS_3:
            carBasePath << NFS_3_CAR_PATH << carName;
            return LibOpenNFS::NFS3::Loader::LoadCar(carBasePath.str(), carOutPath.str());
        case NFSVersion::NFS_3_PS1: {
            carBasePath << "/" << carName;
            auto car = LibOpenNFS::NFS2::Loader<LibOpenNFS::NFS2::PS1>::LoadCar(carBasePath.str(), carOutPath.str(), nfsVersion);
            _BorrowNFS3Handling(car, carName);
            return car;
        }
        case NFSVersion::NFS_4:
            {
                auto const folder = carName.substr(0, carName.find('@')); // after it: which paint
                carBasePath << NFS_4_CAR_PATH << folder;
                auto const out = std::string(CAR_PATH) + "NFS_4/" + folder;
                auto car = LibOpenNFS::NFS4::Loader::LoadCar(carBasePath.str(), out, nfsVersion);
                car.metadata.nfs3ModelHalfSize = car.metadata.nfs4ModelHalfSize; // for races with NFS III physics
                return car;
            }
        case NFSVersion::NFS_4_PS1: {
            auto car = LibOpenNFS::NFS4::PS1::LoadCar(carBasePath.str(), carName);
            _BorrowStakesHandling(car, carName);
            return car;
        }
        case NFSVersion::MCO:
            carBasePath << MCO_CAR_PATH << carName;
            return LibOpenNFS::NFS4::Loader::LoadCar(carBasePath.str(), carOutPath.str(), nfsVersion);
        /*case NFS_5:
            carPath << NFS_5_CAR_PATH << carName;
            return NFS5::LoadCar(carPath.str());
            break;*/
        default:
            CHECK_F(false, "Unknown car type!");
        }
        unreachable();
    }

    // PS1 NFS3 stores handling in a format OpenNFS can't read yet; the original NFS3 physics
    // needs PC carp.txt data. Use the same car's PC version, or the closest PC car for PS1-only
    // models, so PS1 cars can drive on the original physics.
    void CarLoader::_BorrowNFS3Handling(LibOpenNFS::Car &car, std::string const &ps1Name) {
        auto const *info = PS1::FindCar(ps1Name.starts_with("zs") && !PS1::FindCar(ps1Name) ? "z" + ps1Name.substr(2) : ps1Name);
        std::string pcName{info ? info->handling : "f355"};
        auto const cars = std::filesystem::path(RESOURCE_PATH) / "NFS_3" / NFS_3_CAR_PATH.substr(1);
        // The original patrol cars may be missing on a patched install (see RestoreOriginalPolice).
        if (auto const at = pcName.find("origpursuit"); at != std::string::npos && !std::filesystem::exists(cars / pcName / "car.viv"))
            pcName.replace(at, 11, "pursuit");
        if (!std::filesystem::exists(cars / pcName)) pcName = "f355";
        std::filesystem::path const pcPath = cars / pcName;
        if (!std::filesystem::exists(pcPath)) return;
        try {
            auto const pc = LibOpenNFS::NFS3::Loader::LoadCar(pcPath.string(), std::string(CAR_PATH) + "NFS_3_PS1/handling_" + pcName);
            car.physicsData = pc.physicsData;
            car.metadata.nfs3ModelHalfSize = pc.metadata.nfs3ModelHalfSize;
            LOG(INFO) << "PS1 car " << ps1Name << " uses PC NFS3 handling from " << pcName;
        } catch (std::exception const &error) {
            LOG(WARNING) << "Could not borrow NFS3 handling for " << ps1Name << ": " << error.what();
        }
    }

    // How the PlayStation game stores its handling is not decoded. The PC game has nearly all of the same cars.
    void CarLoader::_BorrowStakesHandling(LibOpenNFS::Car &car, std::string const &id) {
        auto const *info = PS1Stakes::FindCar(id);
        auto const root = std::filesystem::path(RESOURCE_PATH);
        auto const usable = [](std::filesystem::path const &folder) {
            std::error_code error;
            return std::filesystem::is_regular_file(folder / "car.viv", error);
        };
        std::string const fallback = info && info->kind == PS1::CarKind::Traffic ? "traffic/sedan4" : "ccor";
        try {
            for (auto const &name : {std::string(info ? info->handling : fallback), fallback}) {
                auto const folder = root / "NFS_4" / NFS_4_CAR_PATH.substr(1) / name;
                if (!usable(folder)) continue;
                auto const pc = LibOpenNFS::NFS4::Loader::LoadCar(folder.string(), std::string(CAR_PATH) + "NFS_4/" + name, NFSVersion::NFS_4);
                car.physicsData = pc.physicsData;
                car.metadata.nfs3ModelHalfSize = car.metadata.nfs4ModelHalfSize = pc.metadata.nfs4ModelHalfSize;
                car.metadata.nfs4RearEngine = pc.metadata.nfs4RearEngine;
                LOG(INFO) << "PS1 High Stakes car " << id << " uses PC handling from " << name;
                return;
            }
            for (auto const &name : {std::string(info ? info->older : "f355"), std::string("f355")}) {
                auto const folder = root / "NFS_3" / NFS_3_CAR_PATH.substr(1) / name;
                if (!usable(folder)) continue;
                auto const pc = LibOpenNFS::NFS3::Loader::LoadCar(folder.string(), std::string(CAR_PATH) + "NFS_3_PS1/handling_" + name);
                car.physicsData = pc.physicsData;
                car.metadata.nfs3ModelHalfSize = pc.metadata.nfs3ModelHalfSize;
                LOG(INFO) << "PS1 High Stakes car " << id << " uses NFS III handling from " << name;
                return;
            }
        } catch (std::exception const &error) {
            LOG(WARNING) << "Could not borrow handling for " << id << ": " << error.what();
        }
    }

    std::shared_ptr<Car> CarLoader::LoadCar(NFSVersion const nfsVersion, std::string const &carName) {
        LibOpenNFS::Car carAsset{_LoadCarAsset(nfsVersion, carName)};
        // Vehicle names are only encoded in mesh Asset files for NFS 3 and 4, we must rely upon part of the filename for other titles
        if (auto &carAssetName{carAsset.metadata.name}; carAssetName.empty()) {
            carAssetName = carName;
        }
        return std::make_shared<Car>(carAsset, carName);
    }

    std::shared_ptr<CarMenuData> CarLoader::LoadCarMenuData(NFSVersion nfsVersion, std::string const &carId) {
        CarMenuData carMenuData(nfsVersion, carId);
        std::stringstream carBasePath, carOutPath;
        carBasePath << RESOURCE_PATH << magic_enum::enum_name(nfsVersion);
        carOutPath << CAR_PATH << magic_enum::enum_name(nfsVersion) << "/" << carId;

        switch (nfsVersion) {
            case NFSVersion::NFS_3:
                {
                    carBasePath << NFS_3_CAR_PATH << carId;
                    // Add-on cars may have FEDATA variants unsupported by the game loader.
                    // Check before calling its assert-based parser so browsing remains safe.
                    auto const metadataPath = carOutPath.str() + "/fedata.eng";
                    if (!std::filesystem::exists(metadataPath)) {
                        LibOpenNFS::Shared::VivArchive archive;
                        if (!LibOpenNFS::Shared::VivArchive::Load(carBasePath.str() + "/car.viv", archive) ||
                            !LibOpenNFS::Shared::VivArchive::ExtractFile(carOutPath.str(), archive, "fedata.eng")) return nullptr;
                    }
                    std::ifstream file(metadataPath, std::ios::binary);
                    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
                    bool valid = bytes.size() >= 207 && bytes[4] == 9 && bytes[5] == 0 && bytes[45] == 40;
                    for (size_t i = 0; valid && i < 40; ++i) {
                        size_t const at = 47 + 4 * i;
                        uint32_t const offset = uint32_t(bytes[at]) | (uint32_t(bytes[at + 1]) << 8) |
                                                (uint32_t(bytes[at + 2]) << 16) | (uint32_t(bytes[at + 3]) << 24);
                        valid = offset < bytes.size() && std::find(bytes.begin() + offset, bytes.end(), 0) != bytes.end();
                    }
                    if (!valid) {
                        LOG(WARNING) << "Skipping unsupported NFS3 car menu data: " << carId;
                        return nullptr;
                    }
                    LibOpenNFS::NFS3::FedataFile fedataFile = LibOpenNFS::NFS3::Loader::LoadCarMenuData(carBasePath.str(), carOutPath.str());
                    carMenuData.LoadMenuData(fedataFile);
                }
                break;
            case NFSVersion::NFS_4:
            case NFSVersion::MCO:
                {
                    carBasePath << (nfsVersion == NFSVersion::NFS_4 ? NFS_4_CAR_PATH : MCO_CAR_PATH) << carId;
                    auto const archivePath = carBasePath.str() + (nfsVersion == NFSVersion::NFS_4 ? "/car.viv" : ".viv");
                    auto const metadataPath = carOutPath.str() + "/fedata.eng";
                    // Installed folders can contain incomplete or differently named add-ons.
                    // Browsing must not call the loader's fatal assertions for these entries.
                    if (!std::filesystem::is_regular_file(archivePath)) return nullptr;
                    if (!std::filesystem::exists(metadataPath)) {
                        LibOpenNFS::Shared::VivArchive archive;
                        if (!LibOpenNFS::Shared::VivArchive::Load(archivePath, archive) ||
                            !LibOpenNFS::Shared::VivArchive::ExtractFile(carOutPath.str(), archive, "fedata.eng")) return nullptr;
                    }
                    LibOpenNFS::NFS4::FedataFile fedataFile;
                    if (!LibOpenNFS::NFS4::FedataFile::Load(metadataPath, fedataFile)) return nullptr;
                    carMenuData.LoadMenuData(fedataFile);
                }
                break;
            case NFSVersion::NFS_3_PS1: {
                auto const *info = PS1::FindCar(carId);
                if (!info) return nullptr;
                carMenuData.carName = info->name;
                carMenuData.vehicleClass = info->speedClass;
                carMenuData.availableToAI = info->kind == PS1::CarKind::Racer && info->id != "zbons";
                carMenuData.police = info->kind == PS1::CarKind::Police;
                carMenuData.bonus = info->id == "zbons";
            } break;
            case NFSVersion::NFS_4_PS1: {
                auto const *info = PS1Stakes::FindCar(carId);
                if (!info) return nullptr;
                carMenuData.carName = info->name;
                carMenuData.vehicleClass = info->speedClass;
                carMenuData.bonus = info->id == "bns1" || info->id == "bns2" || info->id == "xcf1" || info->id == "x993";
                carMenuData.availableToAI = info->kind == PS1::CarKind::Racer && !carMenuData.bonus;
                carMenuData.police = info->kind == PS1::CarKind::Police;
            } break;
                default:
                    throw std::runtime_error(std::format("Unsupported NFSVersion {0}", magic_enum::enum_name(nfsVersion)));
        }

        return std::make_shared<CarMenuData>(carMenuData);
    }
} // namespace OpenNFS
