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

    template<class Load>
    bool LoadWindowBank(std::filesystem::path const &speech, bool british, Load load) {
        auto tryFolder = [&](std::filesystem::path const &dir) {
            for (auto file : {"copspch1.bnk", "COPSPCH1.BNK"}) {
                std::error_code ec;
                auto path = dir/file;
                if (std::filesystem::is_regular_file(path,ec) && load(path)) return true;
            }
            return false;
        };
        if (british) {
            for (auto folder : BritishFolders)
                if (tryFolder(speech/folder)) return true;
            return false;
        }
        return tryFolder(speech/"english") || tryFolder(speech/"ENGLISH");
    }
}
