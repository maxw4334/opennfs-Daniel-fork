#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace OpenNFS::DiscImport {
    // Reads CD images (.iso, raw .bin, or a .cue pointing at one) straight from an
    // ISO 9660 filesystem, so the original games never need installing.
    struct Result {
        bool ok{};
        std::string game;     // resource folder name, e.g. "NFS_4"
        std::string message;  // what happened, for the log or a dialog
        size_t files{};
        bool present{};       // nothing done: the game was there already
    };

    // Identifies the game on `image` and copies its data into `resourceRoot/<game>`
    // with lowercase names, in the layout OpenNFS loads from. `onlyMissing` leaves a game that is there already alone.
    Result ImportImage(std::filesystem::path const &image, std::filesystem::path const &resourceRoot, bool onlyMissing = false);

    // Imports what isn't in `resourceRoot` yet: installed PC games (whole folders or just their contents, in discs/,
    // resources/ or beside them), then every disc image in `discFolder`.
    std::vector<Result> ImportFolder(std::filesystem::path const &discFolder, std::filesystem::path const &resourceRoot);

    // NFS III's regional police cars (Crown Victoria, Talon, Falcon EL, Discovery, original Diablo and Corvette).
    // The modern patch replaces traffic/pursuit with playable cars but keeps the originals in
    // PATCHFL2/BACKUP/Original_cars/TRAFFIC/PURSUIT. Searches resources/NFS_3, discs/ and the folders next to
    // resources (three levels deep, names matched case-insensitively) and copies them into
    // NFS_3/gamedata/carmodel/traffic/origpursuit. Returns how many cars are there afterwards (0-6).
    int RestoreOriginalPolice(std::filesystem::path const &resourceRoot, std::filesystem::path const &discFolder);
} // namespace OpenNFS::DiscImport
