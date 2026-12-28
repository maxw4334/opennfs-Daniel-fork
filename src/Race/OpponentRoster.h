#pragma once
#include "../Menu/CarMenuData.h"
#include "OpponentSettings.h"
#include <memory>

namespace OpenNFS {
    using OpponentCatalog = std::vector<std::shared_ptr<CarMenuData>>;
    bool OnStakesDisc(std::string const &car); // is this car on the PlayStation High Stakes disc?
    OpponentCatalog LoadOpponentCatalog(NFSVersion version);
    std::vector<std::string> SelectOpponentRoster(OpponentCatalog const &catalog, std::string const &player,
                                                 OpponentSettings const &settings, unsigned count);
    // A name for traffic and pursuit cars, which carry none of their own; empty for the rest.
    std::string TrafficCarName(std::string const &id);
    bool IsPoliceCar(NFSVersion version, std::string const &car);
    // What a police player drives: the chosen car if it is a police car, else an original pursuit car.
    std::string DutyCar(NFSVersion version, std::string const &chosen);
    // The make the NFS III police radio has recorded lines for, empty for the rest ("red sports car").
    std::string RadioMake(std::string const &car);
    // Hot Pursuit field: every racer in a different car, as far as possible of makes the police call by name, so
    // the radio tells who is being chased. Same-car and specific-car choices are left as chosen.
    std::vector<std::string> SelectPursuitRoster(OpponentCatalog const &catalog, std::string const &player,
                                                OpponentSettings const &settings, unsigned count);
}
