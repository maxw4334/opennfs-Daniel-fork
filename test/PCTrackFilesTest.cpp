#include "../src/Util/PCTrackFiles.h"
#include "../src/Audio/NFS3/TireSound.h"
#include <chrono>
#include <fstream>
#include <iostream>

int main(int argc, char **argv) {
    using namespace OpenNFS;
    namespace fs = std::filesystem;
    constexpr auto hp = PCTrackFormat::HotPursuit, hs = PCTrackFormat::HighStakes;
    if (argc == 2) {
        int a=0,b=0;
        for (auto const &entry : fs::directory_iterator(argv[1])) {
            a += HasPCTrackFiles(entry.path(),hp);
            b += HasPCTrackFiles(entry.path(),hs);
        }
        std::cout << a << " NFS III, " << b << " High Stakes\n";
    }
    auto root = fs::temp_directory_path()/("onfs-track-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(root)) return 1;
    auto dir = root/"trk001";
    fs::create_directory(dir);
    for (auto name : {"tr01.frd","tr01.col","tr010.qfs","speedsf.bin"}) std::ofstream(dir/name) << "x";
    bool ok = !HasPCTrackFiles(dir,hp);
    std::ofstream(dir/"tr0100a.can") << "x";
    ok &= HasPCTrackFiles(dir,hp) && !HasPCTrackFiles(dir,hs);
    for (auto name : {"tr.frd","tr0.qfs","heights.sim","spdfa.bin","spdra.bin"}) std::ofstream(root/name) << "x";
    ok &= HasPCTrackFiles(root,hs) && !HasPCTrackFiles(root,hp);
    fs::remove_all(root);
    if (!ok) return 2;
    using NFS3::TireSound;
    if (TireSound(0,true,1,0) || TireSound(5,false,1,0) || TireSound(5,true,3,0)) return 3;
    if (!(TireSound(5,true,1,0) > TireSound(5,true,1,1) && TireSound(5,true,1,1)>0)) return 4;
}
