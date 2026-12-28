#include "../src/Race/PoliceDuty.h"
#include <gtest/gtest.h>

using namespace OpenNFS;
using Racer = PoliceDuty::Racer;
using Unit = PoliceDuty::Unit;

TEST(PoliceDuty, SirenPicksTheNearestRacerAndKeepsIt) {
    PoliceDuty duty(2);
    std::vector<Racer> racers{{{0, 0, 100}, 150}, {{0, 0, 60}, 150}};
    duty.Update(.1f, {}, false, racers, {});
    EXPECT_EQ(duty.Suspect(), -1);
    duty.Update(.1f, {}, true, racers, {});
    EXPECT_EQ(duty.Suspect(), 1);
    racers[1].position.z = 160; // the other is a little closer now: stay on this one
    duty.Update(.1f, {}, true, racers, {});
    EXPECT_EQ(duty.Suspect(), 1);
    racers[1].position.z = 900;
    for (int i = 0; i < 130; ++i) duty.Update(.1f, {}, true, racers, {});
    EXPECT_EQ(duty.Suspect(), 0);
}

TEST(PoliceDuty, DispatchPassesOnADistantRacer) {
    PoliceDuty duty(2);
    std::vector<Racer> racers{{{0, 0, 2500}, 150}, {{0, 0, 1800}, 150}};
    for (int i = 0; i < 30; ++i) duty.Update(.1f, {}, true, racers, {});
    EXPECT_EQ(duty.Suspect(), -1);
    for (int i = 0; i < 15; ++i) duty.Update(.1f, {}, true, racers, {});
    EXPECT_EQ(duty.Suspect(), 1);
}

TEST(PoliceDuty, TwoTicketsThenAnArrestAndTheRaceIsOver) {
    PoliceDuty duty(1);
    std::vector<Racer> stopped{{{0, 0, 6}, 5}}, away{{{0, 0, 60}, 120}};
    for (int stop = 1; stop <= 3; ++stop) {
        std::vector<PoliceDuty::Stop> stops;
        float held = 0;
        while (stops.empty() && held < 10) { stops = duty.Update(.1f, {}, true, stopped, {}).stops; held += .1f; }
        ASSERT_EQ(stops.size(), 1u);
        EXPECT_NEAR(held, PoliceDuty::StopSeconds, .3f);
        EXPECT_TRUE(stops[0].byPlayer);
        EXPECT_EQ(stops[0].arrest, stop == 3);
        EXPECT_EQ(duty.Over(), stop == 3);
        // The same stop does not count twice: nothing more until the racer has had time to leave.
        for (int i = 0; i < int((PoliceDuty::AtWindow + PoliceDuty::AfterTicket) * 10) - 10; ++i) EXPECT_TRUE(duty.Update(.1f, {}, true, stopped, {}).stops.empty());
        for (int i = 0; i < 20; ++i) duty.Update(.1f, {}, true, away, {});
    }
    EXPECT_EQ(duty.PlayerTickets(), 2);
    EXPECT_EQ(duty.PlayerArrests(), 1);
}

TEST(PoliceDuty, NoStopWithoutTheSirenOrAtSpeed) {
    PoliceDuty duty(1);
    std::vector<Racer> slow{{{0, 0, 6}, 5}}, fast{{{0, 0, 6}, 45}}, burst{{{0, 0, 6}, 45, true}};
    for (int i = 0; i < 100; ++i) {
        EXPECT_TRUE(duty.Update(.1f, {}, false, slow, {}).stops.empty());
        EXPECT_TRUE(duty.Update(.1f, {}, true, fast, {}).stops.empty());
    }
    std::size_t stops = 0;
    for (int i = 0; i < 40; ++i) stops += duty.Update(.1f, {}, true, burst, {}).stops.size();
    EXPECT_EQ(stops, 1u); // burst tyres: no need to bring it to a halt
}

TEST(PoliceDuty, BackupSendsTheNearestFreeUnitsAndRests) {
    PoliceDuty duty(1);
    std::vector<Racer> racers{{{0, 0, 100}, 150}};
    std::vector<Unit> units{{{0, 0, 900}}, {{0, 0, 300}}, {{0, 0, 200}, 0}, {{0, 0, 500}}};
    auto orders = duty.Update(.1f, {}, true, racers, units);
    EXPECT_EQ(orders.target, (std::vector<int>{-1, -1, -1, -1}));
    ASSERT_TRUE(duty.CallBackup(racers, units, {}));
    EXPECT_FALSE(duty.CallBackup(racers, units, {}));
    orders = duty.Update(.1f, {}, true, racers, units);
    EXPECT_EQ(orders.target, (std::vector<int>{-1, 0, -1, 0}));
    for (int i = 0; i < 760; ++i) orders = duty.Update(.1f, {}, true, racers, units);
    EXPECT_EQ(orders.target[1], -1);
    EXPECT_FALSE(duty.BackupReady());
    for (int i = 0; i < 310; ++i) duty.Update(.1f, {}, true, racers, units);
    EXPECT_TRUE(duty.BackupReady());
}

TEST(PoliceDuty, UnitsCanStopRacersToo) {
    PoliceDuty duty(1);
    std::vector<Racer> racers{{{0, 0, 500}, 0}};
    std::vector<Unit> crew{{{0, 0, 505}, 0}}, passer{{{0, 0, 505}, -2}};
    for (int i = 0; i < 60; ++i) EXPECT_TRUE(duty.Update(.1f, {}, true, racers, passer).stops.empty());
    std::vector<PoliceDuty::Stop> stops;
    for (int i = 0; i < 60 && stops.empty(); ++i) stops = duty.Update(.1f, {}, true, racers, crew).stops;
    ASSERT_EQ(stops.size(), 1u);
    EXPECT_FALSE(stops[0].byPlayer);
}

TEST(PoliceDuty, OverWhenEveryoneIsCaughtOrHome) {
    PoliceDuty duty(2);
    std::vector<Racer> racers{{{0, 0, 500}, 0, false, true}, {{0, 0, 900}, 100}};
    duty.Update(.1f, {}, true, racers, {});
    EXPECT_FALSE(duty.Over());
    EXPECT_EQ(duty.Quarry(racers, {}), 1);
    racers[1].finished = true;
    duty.Update(.1f, {}, true, racers, {});
    EXPECT_TRUE(duty.Over());
    EXPECT_EQ(duty.Quarry(racers, {}), -1);
}

TEST(PoliceDuty, PatrolsTakeOnRacersTheyMeet) {
    PoliceDuty duty(2);
    std::vector<Racer> racers{{{0, 0, 500}, 150}, {{0, 0, 560}, 150}};
    std::vector<Unit> units{{{0, 0, 520}}, {{0, 0, 530}}, {{0, 0, 510}, 1}, {{0, 0, 2000}}};
    auto const orders = duty.Update(.1f, {0, 0, -900}, false, racers, units); // no siren, no call: they act anyway
    EXPECT_EQ(orders.target, (std::vector<int>{0, 1, -1, -1}));               // one each; the crew and the far one do not
    racers[0].position.z = 1100;
    std::vector<int> target;
    for (int i = 0; i < 90; ++i) target = duty.Update(.1f, {0, 0, -900}, false, racers, units).target;
    EXPECT_EQ(target[0], 1); // lost the first, so it helps with the other
}
