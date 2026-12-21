#pragma once
#include "../Menu/CarMenuData.h"
#include "OpponentSettings.h"
#include <memory>

namespace OpenNFS {
    using OpponentCatalog = std::vector<std::shared_ptr<CarMenuData>>;
    OpponentCatalog LoadOpponentCatalog(NFSVersion version);
    std::vector<std::string> SelectOpponentRoster(OpponentCatalog const &catalog, std::string const &player,
                                                 OpponentSettings const &settings, unsigned count);
    // The make the NFS III police radio has recorded lines for, empty for the rest ("red sports car").
    std::string RadioMake(std::string const &car);
    // Hot Pursuit field: every racer in a different car, as far as possible of makes the police call by name, so
    // the radio tells who is being chased. Same-car and specific-car choices are left as chosen.
    std::vector<std::string> SelectPursuitRoster(OpponentCatalog const &catalog, std::string const &player,
                                                OpponentSettings const &settings, unsigned count);
}
