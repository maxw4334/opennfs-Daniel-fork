#pragma once
#include "PS1Cars.h"
#include <string>
#include <vector>

// What is on the PlayStation High Stakes disc: cars, tracks and which of the cars belongs where.
namespace OpenNFS::PS1Stakes {
    using PS1::CarKind;
    struct CarInfo {
        std::string_view id, name; // id: zzz<id>.viv
        CarKind kind;
        std::string_view handling; // the PC High Stakes car it takes its physics from: the same one, or the nearest
        std::string_view older;    // the NFS III car to use when PC High Stakes is not installed
        unsigned speedClass{};     // 0 class AAA/AA, 1 class A, 2 class B
        std::string_view bank;     // its engine is another car's: z<bank>eng.viv
    };
    // Names from the disc's own text. The far away copies ("s") and the close ones ("h") are not cars of their own.
    inline constexpr std::array Cars{
        CarInfo{"mslk", "Mercedes SLK 230", CarKind::Racer, "mslk", "f355", 2, ""},
        CarInfo{"bmwz", "BMW Z3 Roadster 2.8", CarKind::Racer, "bz3r", "f355", 2, ""},
        CarInfo{"cmro", "Chevrolet Camaro Z28", CarKind::Racer, "ccam", "corv", 2, ""},
        CarInfo{"tram", "Pontiac Firebird T/A", CarKind::Racer, "pfir", "corv", 2, ""},
        CarInfo{"adb7", "Aston Martin DB7", CarKind::Racer, "jxkr", "f355", 1, ""},
        CarInfo{"jxkr", "Jaguar XKR", CarKind::Racer, "jxkr", "f355", 1, ""},
        CarInfo{"bmwm", "BMW M5", CarKind::Racer, "bmw5", "f355", 1, ""},
        CarInfo{"corv", "Chevrolet Corvette", CarKind::Racer, "ccor", "corv", 1, ""},
        CarInfo{"f550", "Ferrari 550 Maranello", CarKind::Racer, "fm50", "fm50", 1, ""},
        CarInfo{"p993", "Porsche 911 Turbo", CarKind::Racer, "p911", "f355", 1, ""},
        CarInfo{"f375", "Ferrari F50", CarKind::Racer, "ff50", "diab", 0, ""},
        CarInfo{"diab", "Lamborghini Diablo SV", CarKind::Racer, "ldia", "diab", 0, ""},
        CarInfo{"mclk", "Mercedes CLK-GTR", CarKind::Racer, "mclk", "merc", 0, ""},
        CarInfo{"mcf1", "McLaren F1 GTR", CarKind::Racer, "mcf1", "merc", 0, ""},
        CarInfo{"xcf1", "Chevrolet Corvette (bonus)", CarKind::Racer, "ccor", "corv", 0, ""},
        CarInfo{"x993", "Porsche 911 (bonus)", CarKind::Racer, "b911", "diab", 0, ""},
        CarInfo{"bns1", "Phantom", CarKind::Racer, "elni", "elni", 0, ""},
        CarInfo{"bns2", "Titan", CarKind::Racer, "knoc", "elni", 0, ""},
        CarInfo{"ccpr", "Caprice pursuit", CarKind::Police, "traffic/pursuit/caprice", "traffic/origpursuit/0000", 1, ""},
        CarInfo{"ccov", "Corvette pursuit", CarKind::Police, "pcor", "traffic/origpursuit/0005", 1, ""},
        CarInfo{"udbl", "Diablo SV pursuit", CarKind::Police, "pdia", "traffic/origpursuit/0001", 0, "cdbl"},
        CarInfo{"abmw", "BMW M5 pursuit (Scotland)", CarKind::Police, "pbmw", "traffic/origpursuit/0000", 1, "cbmw"},
        CarInfo{"adbl", "Diablo SV pursuit (Scotland)", CarKind::Police, "pdia", "traffic/origpursuit/0001", 0, "cdbl"},
        CarInfo{"bbmw", "BMW M5 pursuit (England)", CarKind::Police, "pbmw", "traffic/origpursuit/0000", 1, "cbmw"},
        CarInfo{"bcmr", "Porsche 911 pursuit (England)", CarKind::Police, "pp91", "traffic/origpursuit/0005", 1, "ccmr"},
        CarInfo{"bdbl", "Diablo SV pursuit (England)", CarKind::Police, "pdia", "traffic/origpursuit/0001", 0, "cdbl"},
        CarInfo{"fbmw", "BMW M5 pursuit (France)", CarKind::Police, "pbmw", "traffic/origpursuit/0000", 1, "cbmw"},
        CarInfo{"fcmr", "Porsche 911 pursuit (France)", CarKind::Police, "pp91", "traffic/origpursuit/0005", 1, "ccmr"},
        CarInfo{"fdbl", "Diablo SV pursuit (France)", CarKind::Police, "pdia", "traffic/origpursuit/0001", 0, "cdbl"},
        CarInfo{"gbmw", "BMW M5 pursuit (Germany)", CarKind::Police, "pbmw", "traffic/origpursuit/0000", 1, "cbmw"},
        CarInfo{"gcmr", "Porsche 911 pursuit (Germany)", CarKind::Police, "pp91", "traffic/origpursuit/0005", 1, "ccmr"},
        CarInfo{"gdbl", "Diablo SV pursuit (Germany)", CarKind::Police, "pdia", "traffic/origpursuit/0001", 0, "cdbl"},
        CarInfo{"army", "Army truck", CarKind::Traffic, "traffic/truck50s", "traffic/0000", 2, ""},
        CarInfo{"beep", "Off-roader", CarKind::Traffic, "traffic/suv", "traffic/0003", 2, ""},
        CarInfo{"bmw5", "BMW saloon", CarKind::Traffic, "traffic/sedan4", "traffic/0002", 2, ""},
        CarInfo{"cbus", "City bus", CarKind::Traffic, "traffic/bus", "traffic/0013", 2, ""},
        CarInfo{"comc", "Small pickup", CarKind::Traffic, "traffic/pickup", "traffic/0015", 2, ""},
        CarInfo{"cuca", "Barracuda", CarKind::Traffic, "traffic/sedan2", "traffic/0004", 2, ""},
        CarInfo{"f500", "Ford pickup", CarKind::Traffic, "traffic/pickup", "traffic/0006", 2, ""},
        CarInfo{"guat", "Quattro saloon", CarKind::Traffic, "traffic/sedan4", "traffic/0001", 2, ""},
        CarInfo{"logt", "Logging truck", CarKind::Traffic, "traffic/semi", "traffic/0005", 2, ""},
        CarInfo{"merc", "Mercedes convertible", CarKind::Traffic, "traffic/sedan2", "traffic/0008", 2, ""},
        CarInfo{"pkup", "Old pickup", CarKind::Traffic, "traffic/pickup", "traffic/0015", 2, ""},
        CarInfo{"riat", "Miata", CarKind::Traffic, "traffic/hatchbk", "traffic/0009", 2, ""},
        CarInfo{"sand", "Land Cruiser", CarKind::Traffic, "traffic/suv", "traffic/0007", 2, ""},
        CarInfo{"sbus", "School bus", CarKind::Traffic, "traffic/bus", "traffic/0013", 2, ""},
        CarInfo{"taxi", "Taxi", CarKind::Traffic, "traffic/sedan4", "traffic/0014", 2, ""},
        CarInfo{"tbus", "Coach", CarKind::Traffic, "traffic/bus", "traffic/0013", 2, ""},
        CarInfo{"ton1", "Delivery truck", CarKind::Traffic, "traffic/truck50s", "traffic/0005", 2, ""},
        CarInfo{"ton2", "Box truck", CarKind::Traffic, "traffic/truck50s", "traffic/0005", 2, ""},
        CarInfo{"van", "Van", CarKind::Traffic, "traffic/minivan", "traffic/0011", 2, ""},
        CarInfo{"wolw", "Volvo estate", CarKind::Traffic, "traffic/wagon", "traffic/0016", 2, ""},
    };
    constexpr CarInfo const *FindCar(std::string_view id) {
        for (auto const &car : Cars) if (car.id == id) return &car;
        return nullptr;
    }

    // The ten circuits, with the name the disc gives them and the PC game's folder for the same place. There is no ztr01.
    struct TrackInfo { std::string_view id, name, pc; };
    inline constexpr std::array Tracks{
        TrackInfo{"ztr00", "Snowy Ridge", "snowy"},   TrackInfo{"ztr02", "Dolphin Cove", "coastal"}, TrackInfo{"ztr03", "Route Adonf", "france"},
        TrackInfo{"ztr04", "Kindiak Park", "park"},   TrackInfo{"ztr05", "Celtic Ruins", "hills"},   TrackInfo{"ztr06", "Landstrasse", "germany"},
        TrackInfo{"ztr07", "Durham Road", "uk"},      TrackInfo{"ztr08", "Raceway 2", "gt2"},        TrackInfo{"ztr09", "Raceway", "gt1"},
        TrackInfo{"ztr10", "Raceway 3", "gt3"},
    };
    constexpr TrackInfo const *FindTrack(std::string_view id) {
        for (auto const &track : Tracks) if (track.id == id) return &track;
        return nullptr;
    }

    // The PC folder of the same place, for what both games share: dispatch voices, officers, menu models. Others stay as they are.
    inline std::string PcPlace(std::string const &track) {
        auto const *info = FindTrack(track);
        return info ? std::string(info->pc) : track;
    }

    // Eight patrols: mostly the local car with two faster ones among them, as on the PC tracks.
    inline std::vector<std::string> PatrolCars(std::string_view track) {
        auto const mix = [](char const *local, char const *first, char const *second) { return std::vector<std::string>{local, local, local, first, local, local, local, second}; };
        if (track == "ztr03") return mix("fbmw", "fcmr", "fdbl");
        if (track == "ztr05") return mix("abmw", "adbl", "adbl");
        if (track == "ztr06") return mix("gbmw", "gcmr", "gdbl");
        if (track == "ztr07") return mix("bbmw", "bcmr", "bdbl");
        return mix("ccpr", "ccov", "udbl");
    }
    inline std::vector<std::string> TrafficCars(std::string_view track) {
        if (track == "ztr03" || track == "ztr05" || track == "ztr06" || track == "ztr07") return {"bmw5", "wolw", "tbus", "guat", "ton2", "merc", "van", "riat"};
        if (track == "ztr00" || track == "ztr04") return {"sand", "f500", "logt", "beep", "wolw", "pkup", "army", "van", "comc"};
        return {"taxi", "cbus", "guat", "van", "merc", "f500", "sbus", "cuca", "ton1", "riat"};
    }
}
