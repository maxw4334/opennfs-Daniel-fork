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
    void Data(fs::path const &to, int tracks) { // what "Data" of an installed game holds, in its mixed case
        for (int i = 0; i < tracks; ++i) Put(to / "TRACKS" / ("TRACK" + std::to_string(i)) / "TR.FRD");
        Put(to / "CARS/B911/CAR.VIV");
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
    // What is in place stays.
    {
        auto const game = root / "kept";
        Data(game / "discs/data", 5);
        Put(game / "resources/NFS_4/data/tracks/mine/tr.frd");
        Put(game / "resources/NFS_4/data/cars/mine/car.viv");
        if (!DiscImport::ImportFolder(game / "discs", game / "resources").empty() || !fs::exists(game / "resources/NFS_4/data/tracks/mine/tr.frd")) { ++failed; std::cerr << "replaced\n"; }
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
