#include "../src/Loaders/DiscImport.h"
#include <chrono>
#include <fstream>
#include <iostream>

// PC High Stakes is found however its files were dropped in.
namespace fs = std::filesystem;
using namespace OpenNFS;
namespace {
    void Put(fs::path const &file, std::string const &text = "x") {
        fs::create_directories(file.parent_path());
        std::ofstream(file) << text;
    }
    std::string const Viv = std::string("BIGF\0\0\0\x30\0\0\0\1\0\0\0\x20\0\0\0\x20\0\0\0\x10" "car.fce\0\x14\x10\x10\0" "abcd", 40);
    std::string const OldViv = std::string("BIGF\0\0\0\x30\0\0\0\1\0\0\0\x20\0\0\0\x20\0\0\0\x10" "car.fce\0\0\0\0\0" "abcd", 40);
    void Track(fs::path const &to) { for (auto const *file : {"TR.FRD", "TR0.QFS", "HEIGHTS.SIM", "SPDFA.BIN", "SPDRA.BIN"}) Put(to / file); }
    void Data(fs::path const &to, int tracks) { // what "Data" of an installed game holds, in its mixed case
        for (int i = 0; i < tracks; ++i) Track(to / "TRACKS" / ("TRACK" + std::to_string(i)));
        Put(to / "CARS/B911/CAR.VIV", Viv);
        Put(to / "AUDIO/SPEECH/B.BNK");
        Put(to / "AUDIO/SFX/A.BNK");
        Put(to / "PLAC.VIV");
    }
}
int main() {
    auto const root = fs::temp_directory_path() / ("onfs-import-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int failed = 0, number = 0;
    auto const check = [&](char const *what, auto &&lay, bool expected, int tracks = 3) {
        auto const game = root / std::to_string(++number), discs = game / "discs", resources = game / "resources";
        fs::create_directories(discs);
        Put(resources / "misc/keep");
        lay(discs, resources);
        auto const results = DiscImport::ImportFolder(discs, resources);
        auto const data = resources / "NFS_4/data";
        bool ok = fs::exists(data / "tracks/track0/tr.frd") == expected && fs::exists(data / "cars/b911/car.viv") == expected;
        if (expected) ok &= fs::exists(data / "audio/sfx/a.bnk") && fs::exists(data / "plac.viv") && fs::exists(data / ("tracks/track" + std::to_string(tracks - 1)));
        ok &= !fs::exists(data / "need for speed.bin") && !fs::exists(resources / "NFS_4.importing");
        // The second start finds it in place and does nothing.
        if (expected) for (auto const &again : DiscImport::ImportFolder(discs, resources)) ok &= !again.ok;
        if (!ok) { ++failed; std::cerr << what << "\n"; for (auto const &r : results) std::cerr << "  " << r.message << "\n"; }
    };
    check("whole game folder", [](auto const &d, auto const &) { Data(d / "High Stakes/Data", 3); }, true);
    check("data folder alone", [](auto const &d, auto const &) { Data(d / "data", 3); }, true);
    check("contents loose in discs, beside images, with a poorer copy in data", [](auto const &d, auto const &) {
        Data(d, 3); Data(d / "data", 1); Put(d / "need for speed.bin"); Put(d / "nfs4.exe"); }, true);
    check("deep", [](auto const &d, auto const &) { Data(d / "a/b/data", 3); }, true);
    check("data in resources", [](auto const &, auto const &r) { Data(r / "data", 3); }, true);
    check("NFS_4 without its data folder", [](auto const &, auto const &r) { Data(r / "NFS_4", 3); }, true);
    check("beside resources", [](auto const &d, auto const &) { Data(d / "../bin/data", 3); }, true);
    check("tracks without cars", [](auto const &d, auto const &) { Put(d / "TRACKS/A/TR.FRD"); }, false);
    check("nothing", [](auto const &, auto const &) {}, false);
    // Single folders, loose, in several places (the owner's), with an NFS III car among them; one more track later on.
    {
        auto const game = root / "loose", data = game / "resources/NFS_4/data";
        Track(game / "resources/ATLANTIC"); Track(game / "bin/GT2"); Track(game / "discs/some/PARK");
        Put(game / "discs/HILLS/TR.FRD");
        Put(game / "resources/B911/CAR.VIV", Viv); Put(game / "bin/CAPRICE/car.viv", Viv); Put(game / "discs/diab/car.viv", OldViv);
        Put(game / "discs/TRAFFIC/PURSUIT/HATCHBK/car.viv", Viv);
        auto const results = DiscImport::ImportFolder(game / "discs", game / "resources");
        bool ok = results.size() == 1 && results[0].ok && results[0].message.find("3 tracks, 1 cars, 2 traffic") != std::string::npos &&
                  results[0].message.find("hills lacks tr0.qfs") != std::string::npos;
        for (auto const *f : {"tracks/atlantic/tr.frd", "tracks/gt2/heights.sim", "tracks/park/tr0.qfs", "cars/b911/car.viv", "cars/traffic/pursuit/caprice/car.viv",
                              "cars/traffic/pursuit/hatchbk/car.viv"}) ok &= fs::exists(data / f);
        ok &= !fs::exists(data / "cars/diab") && !fs::exists(data / "tracks/hills") && DiscImport::ImportFolder(game / "discs", game / "resources").empty();
        Track(game / "discs/UK");
        ok &= DiscImport::ImportFolder(game / "discs", game / "resources").size() == 1 && fs::exists(data / "tracks/uk/tr.frd");
        if (!ok) { ++failed; std::cerr << "loose folders\n"; for (auto const &r : results) std::cerr << "  " << r.message << "\n"; }
    }
    // What is in place stays.
    {
        auto const game = root / "kept";
        Data(game / "discs/data", 5);
        Put(game / "resources/NFS_4/data/tracks/track1/tr.frd", "mine");
        Put(game / "resources/NFS_4/data/cars/mine/car.viv");
        DiscImport::ImportFolder(game / "discs", game / "resources");
        if (fs::file_size(game / "resources/NFS_4/data/tracks/track1/tr.frd") != 4 || !fs::exists(game / "resources/NFS_4/data/cars/mine/car.viv")) { ++failed; std::cerr << "replaced\n"; }
    }
    // A Hot Pursuit folder is not High Stakes.
    {
        auto const game = root / "hp";
        for (auto const *f : {"gamedata/tracks/trk000/tr00.frd", "gamedata/carmodel/diab/car.viv", "fedata/x"}) Put(game / "discs/NFS3" / f);
        auto const results = DiscImport::ImportFolder(game / "discs", game / "resources");
        if (results.size() != 1 || results[0].game != "NFS_3" || !fs::exists(game / "resources/NFS_3/gamedata/carmodel/diab/car.viv")) { ++failed; std::cerr << "hot pursuit\n"; }
    }
    fs::remove_all(root);
    return failed;
}
