#pragma once
#include <filesystem>
#include <string>

namespace OpenNFS {
    enum class PCTrackFormat { HotPursuit, HighStakes };

    // Retail installs can have both games' circuits in the same folder.
    // Match the loader's required inputs before offering a route in the UI.
    inline bool HasPCTrackFiles(std::filesystem::path const &dir, PCTrackFormat format) {
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec)) return false;
        auto has = [&](std::string const &name) {
            auto const file = dir / name;
            return std::filesystem::is_regular_file(file, ec) && std::filesystem::file_size(file, ec) > 0 && !ec;
        };
        if (format == PCTrackFormat::HighStakes)
            return has("tr.frd") && has("tr0.qfs") && has("heights.sim") && has("spdfa.bin") && has("spdra.bin");
        auto stem = dir.filename().string();
        if (auto pos = stem.find("k0"); pos != std::string::npos) stem.erase(pos, 2);
        return has(stem + ".frd") && has(stem + ".col") && has(stem + "0.qfs") &&
               has(stem + "00a.can") && has("speedsf.bin");
    }
}
