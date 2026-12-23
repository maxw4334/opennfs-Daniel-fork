#pragma once
#include <array>
#include <span>
#include <string_view>

namespace OpenNFS::PS1 {
    enum class CarKind { Racer, Police, Traffic };
    struct CarInfo {
        std::string_view id, name;
        CarKind kind;
        std::string_view handling; // the PC car it borrows its physics from: the same one, or the nearest
        unsigned speedClass{};     // as on PC: 0 class A, 1 class B
    };
    // Every car on the NFS III PS1 disc. zs* files repeat the racers in less detail and are left out.
    inline constexpr std::array Cars{
        CarInfo{"zdiab", "Lamborghini Diablo SV", CarKind::Racer, "diab", 0},
        CarInfo{"zcoun", "Lamborghini Countach", CarKind::Racer, "cout", 1},
        CarInfo{"zcorv", "Chevrolet Corvette", CarKind::Racer, "corv", 1},
        CarInfo{"zf355", "Ferrari 355 F1", CarKind::Racer, "f355", 1},
        CarInfo{"zf550", "Ferrari 550 Maranello", CarKind::Racer, "fm50", 0},
        CarInfo{"zjagr", "Jaguar XJR-15", CarKind::Racer, "jxjr", 0},
        CarInfo{"zmclk", "Mercedes CLK-GTR", CarKind::Racer, "merc", 0},
        CarInfo{"znazc", "Italdesign Nazca C2", CarKind::Racer, "scig", 0},
        CarInfo{"zbons", "El Nino", CarKind::Racer, "elni", 0},
        CarInfo{"zcrow", "Crown Victoria police (PS1)", CarKind::Police, "traffic/origpursuit/0000"},
        CarInfo{"zcop2", "Diablo pursuit (PS1)", CarKind::Police, "traffic/origpursuit/0001"},
        CarInfo{"ztaln", "Eagle Talon police (PS1)", CarKind::Police, "traffic/origpursuit/0002"},
        CarInfo{"zchev", "Chevrolet sheriff (PS1)", CarKind::Police, "traffic/origpursuit/0003"},
        CarInfo{"zlrov", "Land Rover Discovery police (PS1)", CarKind::Police, "traffic/origpursuit/0004"},
        CarInfo{"zlam", "Lamborghini LM002 police (PS1)", CarKind::Police, "traffic/origpursuit/0004"},
        CarInfo{"zcop1", "Corvette pursuit (PS1)", CarKind::Police, "traffic/origpursuit/0005"},
        CarInfo{"zarmy", "Army truck (PS1)", CarKind::Traffic, "traffic/0000"},
        CarInfo{"zquat", "Quattro saloon (PS1)", CarKind::Traffic, "traffic/0001"},
        CarInfo{"zbmw5", "BMW saloon (PS1)", CarKind::Traffic, "traffic/0002"},
        CarInfo{"zjeep", "Jeep (PS1)", CarKind::Traffic, "traffic/0003"},
        CarInfo{"zcuda", "Barracuda (PS1)", CarKind::Traffic, "traffic/0004"},
        CarInfo{"zsate", "Satellite (PS1)", CarKind::Traffic, "traffic/0004"},
        CarInfo{"zton1", "Delivery truck (PS1)", CarKind::Traffic, "traffic/0005"},
        CarInfo{"zton2", "Box truck (PS1)", CarKind::Traffic, "traffic/0005"},
        CarInfo{"zford", "Ford pickup (PS1)", CarKind::Traffic, "traffic/0006"},
        CarInfo{"zland", "Land Cruiser (PS1)", CarKind::Traffic, "traffic/0007"},
        CarInfo{"zmerc", "Mercedes convertible (PS1)", CarKind::Traffic, "traffic/0008"},
        CarInfo{"zmiat", "Miata (PS1)", CarKind::Traffic, "traffic/0009"},
        CarInfo{"zvan", "Van (PS1)", CarKind::Traffic, "traffic/0011"},
        CarInfo{"zsbus", "School bus (PS1)", CarKind::Traffic, "traffic/0013"},
        CarInfo{"zcbus", "City bus (PS1)", CarKind::Traffic, "traffic/0013"},
        CarInfo{"ztbus", "Coach (PS1)", CarKind::Traffic, "traffic/0013"},
        CarInfo{"ztaxi", "Taxi (PS1)", CarKind::Traffic, "traffic/0014"},
        CarInfo{"zcomc", "Small pickup (PS1)", CarKind::Traffic, "traffic/0015"},
        CarInfo{"zpkup", "Old pickup (PS1)", CarKind::Traffic, "traffic/0015"},
        CarInfo{"zvolw", "Volvo estate (PS1)", CarKind::Traffic, "traffic/0016"},
    };
    constexpr CarInfo const *FindCar(std::string_view id) {
        for (auto const &car : Cars) if (car.id == id) return &car;
        return nullptr;
    }
}
