#pragma once

#include <string>
#include <Common/NFSVersion.h>

#include "../Physics/Car.h"
#include "../Menu/CarMenuData.h"


namespace OpenNFS {
    class CarLoader {
      public:
        static std::shared_ptr<Car> LoadCar(NFSVersion nfsVersion, std::string const &carName);
        static std::shared_ptr<CarMenuData> LoadCarMenuData(NFSVersion nfsVersion, std::string const &carName);

      private:
        static LibOpenNFS::Car _LoadCarAsset(NFSVersion nfsVersion, std::string const &carName); // TODO: BETTER NAME
        static void _BorrowStakesHandling(LibOpenNFS::Car &car, std::string const &id);
        static void _BorrowNFS3Handling(LibOpenNFS::Car &car, std::string const &ps1Name);
    };
} // namespace OpenNFS
