#include "../src/Audio/NFS3/TireSound.h"

int main() {
    using namespace OpenNFS::NFS3;
    auto launch = [](unsigned tick) { return LaunchSkid(tick, 2, 1.f, 12.f, false, false); };
    if (launch(511) || launch(512) || launch(572)) return 1;
    if (!(launch(528) > launch(560) && launch(560) > 0)) return 2;
    if (LaunchSkid(530, 1, 1, 0, true, false) || LaunchSkid(530, 2, .4f, 4, false, false) ||
        LaunchSkid(530, 2, 1, 5, true, true) || LaunchSkid(530, 2, 1, 50, true, false)) return 3;
    if (!(LaunchSkid(700, 2, 1, 10, true, false) > 0)) return 4;
    if (TireSound(launch(530), false, 1, 0) || TireSound(launch(530), true, 3, 0)) return 5;
    if (!(TireSound(launch(530), true, 1, 0) > TireSound(launch(530), true, 1, 1) &&
          TireSound(launch(530), true, 1, 1) > 0)) return 6;
}
