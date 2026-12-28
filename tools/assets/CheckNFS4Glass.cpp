#include <NFS4/PC/NFS4Loader.h>
#include <iostream>
#include <map>
#include <string_view>

namespace OpenNFS::Tools::Assets {
    // Which parts of High Stakes cars have see-through polygons (0x8), which of those are windows (0x20), and whether
    // there is a cabin to be seen behind them. Uses the loader the game uses.
    int CheckNFS4Glass(int argc, char **argv) {
        if (argc < 3) {
            std::cerr << "Usage: AssetTool nfs4-glass extraction-root car-directory...\n";
            return 1;
        }
        int failures = 0;
        for (int i = 2; i < argc; ++i) {
            try {
                std::string const path = argv[i], out = std::string(argv[1]) + "/" + std::to_string(i);
                auto const car = LibOpenNFS::NFS4::Loader::LoadCar(path, out, NFSVersion::NFS_4);
                std::cout << path.substr(path.find("cars/") + 5) << ":";
                bool cabin = false;
                for (auto const &mesh : car.metadata.meshes) {
                    cabin |= mesh.name == ":OC";
                    unsigned windows = 0, other = 0, opaque = 0;
                    glm::vec3 lo(1e9f), hi(-1e9f);
                    for (std::size_t v = 0; v + 2 < mesh.m_polygon_flags.size(); v += 3) {
                        auto const flags = mesh.m_polygon_flags[v];
                        if ((flags & 0x20) && !(flags & 8)) ++opaque;
                        if (!(flags & 8)) continue;
                        ++(flags & 0x20 ? windows : other);
                        if (flags & 0x20) continue;
                        for (std::size_t k = v; k < v + 3; ++k) {
                            lo = glm::min(lo, mesh.m_vertices.at(k) + mesh.position);
                            hi = glm::max(hi, mesh.m_vertices.at(k) + mesh.position);
                        }
                    }
                    bool const drawn = mesh.name == ":HB" || std::string_view(mesh.name).starts_with(":O") || std::string_view(mesh.name).starts_with(":H");
                    if (!drawn || (!windows && !other && !opaque)) continue;
                    std::cout << "  " << mesh.name << " glass " << windows;
                    if (opaque) std::cout << " solid windows " << opaque;
                    if (other) std::cout << " other see-through " << other << " at (" << lo.x << ' ' << lo.y << ' ' << lo.z << ")..(" << hi.x << ' ' << hi.y << ' ' << hi.z << ")";
                }
                std::cout << (cabin ? "  cabin" : "  NO CABIN") << '\n';
            } catch (std::exception const &error) {
                std::cout << argv[i] << ": " << error.what() << '\n';
                ++failures;
            }
        }
        return failures != 0;
    }
}
