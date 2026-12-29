#pragma once
#include "../../Scene/NFS4TrackIdentity.h"
#include <filesystem>

namespace OpenNFS::NFS4 {
    // Bank 12 (Celtic Ruins) and 14 (Durham Road) share British police speech.
    inline bool BritishPolice(std::string const &track) {
        try {
            int const index = OriginalTrackIndex(track);
            return index == 0 || index == 5;
        } catch (std::invalid_argument const &) { return false; }
    }

    inline constexpr char const *BritishFolders[]{"british","BRITISH","British","uk","UK","english/british","ENGLISH/BRITISH"};

    inline bool FrenchPolice(std::string track) {
        for (auto &c : track) c=char(std::tolower(static_cast<unsigned char>(c)));
        return track=="france" || track=="ztr03" || track=="route adonf";
    }

    inline constexpr char const *FrenchFolders[]{"french","FRENCH","French"};

    template<class Load>
    bool LoadWindowBank(std::filesystem::path const &speech, bool british, Load load, std::filesystem::path const &regionalDir = {}) {
        auto tryFolder = [&](std::filesystem::path const &dir) {
            for (auto file : {"copspch1.bnk", "COPSPCH1.BNK"}) {
                std::error_code ec;
                auto path = dir/file;
                if (std::filesystem::is_regular_file(path,ec) && load(path)) return true;
            }
            return false;
        };
        if (!regionalDir.empty()) return tryFolder(regionalDir);
        if (british) {
            for (auto folder : BritishFolders)
                if (tryFolder(speech/folder)) return true;
            return false;
        }
        return tryFolder(speech/"english") || tryFolder(speech/"ENGLISH");
    }
}
