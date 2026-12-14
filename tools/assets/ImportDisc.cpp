#include "../../src/Loaders/DiscImport.h"

#include <iostream>

namespace OpenNFS::Tools::Assets {
    int ImportDisc(int argc, char **argv) {
        if (argc != 3) {
            std::cerr << "Usage: AssetTool import-disc image.(bin|cue|iso) resources-directory\n";
            return 2;
        }
        auto const result = DiscImport::ImportImage(argv[1], argv[2]);
        std::cout << result.message << "\n";
        return result.ok ? 0 : 1;
    }
} // namespace OpenNFS::Tools::Assets
