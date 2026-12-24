#include "../src/Race/Replay/Director.h"
#include "../src/Race/Replay/Recording.h"
#include <gtest/gtest.h>

using namespace OpenNFS::Replay;

namespace {
    std::vector<CarMoment> At(float x) {
        CarMoment car;
        car.position[0] = {x, 0, 0};
        car.rpm = std::uint16_t(1000 + x);
        return {car};
    }
}

TEST(Replay, ShowsBetweenMomentsAndCutsAtResets) {
    Recording tape;
    for (int i = 0; i <= 64; ++i)
        if (tape.Advance(i ? 1. / 32 : 0.)) tape.Take(At(i < 40 ? float(i) : 500.f + float(i)));
    EXPECT_NEAR(tape.End() - tape.Begin(), 2., 1e-6);
    EXPECT_NEAR(tape.At(10.5 / 32)[0].position[0].x, 10.5f, 1e-3f);
    EXPECT_NEAR(tape.CarAt(10.5 / 32, 0).position[0].x, 10.5f, 1e-3f);
    // Put back on the road between 39 and 40: never seen in between.
    EXPECT_NEAR(tape.At(39.4 / 32)[0].position[0].x, 39.f, 1e-3f);
    EXPECT_NEAR(tape.At(39.6 / 32)[0].position[0].x, 540.f, 1e-3f);
    EXPECT_NEAR(tape.At(99.)[0].position[0].x, 564.f, 1e-3f);
}

TEST(Replay, KeepsMemoryBoundedAndDropsTheOldest) {
    Recording tape;
    tape.SetBudget(100 * sizeof(CarMoment));
    for (int i = 0; i < 1000; ++i)
        if (tape.Advance(1. / 32)) tape.Take(At(float(i)));
    EXPECT_NEAR((tape.End() - tape.Begin()) * 32, 99., .1);
    EXPECT_NEAR(tape.At(tape.End())[0].position[0].x, 999.f, 1e-3f);
}

TEST(Replay, SoundsAreHeardOnceForwardsAndNotBackwards) {
    Recording tape;
    for (int i = 0; i < 10; ++i) {
        tape.Advance(.1);
        tape.Note({.kind = Sound::Kind::Radar, .slot = unsigned(i)});
    }
    std::vector<unsigned> heard;
    auto const hear = [&](Sound const &s) { heard.push_back(s.slot); };
    for (double t = 0; t < 1.05; t += .03) tape.Sounds(t, t + .03, hear);
    ASSERT_EQ(heard.size(), 10u);
    for (unsigned i = 0; i < 10; ++i) EXPECT_EQ(heard[i], i);
    tape.Sounds(.9, .2, hear);
    EXPECT_EQ(heard.size(), 10u);
}

TEST(Replay, TapePlaysPausesWindsAndChangesSpeed) {
    Playhead tape(10, 30);
    tape.Step(1);
    EXPECT_DOUBLE_EQ(tape.Time(), 11);
    tape.Faster(1);
    tape.Step(1);
    EXPECT_DOUBLE_EQ(tape.Time(), 13);
    tape.Faster(-5);
    EXPECT_DOUBLE_EQ(tape.Speed(), .5);
    tape.Step(1);
    EXPECT_DOUBLE_EQ(tape.Time(), 13.5);
    tape.TogglePlay();
    tape.Step(1);
    EXPECT_DOUBLE_EQ(tape.Time(), 13.5);
    tape.Faster(1);
    tape.Run(Playhead::Motion::Rewind);
    tape.Step(.5);
    EXPECT_DOUBLE_EQ(tape.Time(), 11.5);
    tape.Step(5); // stops at the start, ready to play
    EXPECT_DOUBLE_EQ(tape.Time(), 10);
    EXPECT_TRUE(tape.Paused());
    tape.TogglePlay();
    tape.Run(Playhead::Motion::Forward);
    tape.TogglePlay(); // out of fast forward, back to playing
    EXPECT_FALSE(tape.Paused());
    EXPECT_DOUBLE_EQ(tape.Pace(), 1);
    tape.Step(100);
    EXPECT_TRUE(tape.Paused());
    tape.TogglePlay(); // from the top
    EXPECT_DOUBLE_EQ(tape.Time(), 10);
}

TEST(Replay, ReadsBothGamesCameraFiles) {
    auto put = [](std::vector<std::uint8_t> &out, std::uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back(std::uint8_t(v >> (8 * i))); };
    std::vector<std::uint8_t> nfs3;
    for (std::uint32_t v : {1u, 1u, 100u << 16, 5u << 16, std::uint32_t(-(50 << 16)), 0u, 0u, 0u, 0xffffffffu}) put(nfs3, v);
    auto spots = ParseTrackCameras(nfs3);
    ASSERT_EQ(spots.size(), 1u);
    EXPECT_EQ(spots[0].position, glm::vec3(-100, 5, -50));
    std::vector<std::uint8_t> highStakes;
    put(highStakes, 1);
    for (int i = 0; i < 17; ++i) put(highStakes, i == 1 ? std::bit_cast<std::uint32_t>(12.5f) : i == 2 ? std::bit_cast<std::uint32_t>(2.f) : 0u);
    spots = ParseTrackCameras(highStakes);
    ASSERT_EQ(spots.size(), 1u);
    EXPECT_EQ(spots[0].position, glm::vec3(-12.5f, 2, 0));
    nfs3.pop_back();
    EXPECT_TRUE(ParseTrackCameras(nfs3).empty());
    EXPECT_TRUE(ParseTrackCameras({}).empty());
}

TEST(Replay, CameraAnglesAlternateAndNeverLoseTheCar) {
    std::vector<Director::RoadPoint> road;
    for (int i = 0; i < 1000; ++i) road.push_back({{0, 0, i * 5.f}, {-9, 0, i * 5.f}, {9, 0, i * 5.f}});
    Director director(road, {{{12, 6, 400}, true}, {{0, 0, 90000}, true}});
    EXPECT_GT(director.Spots().size(), 40u);
    auto const open = [](glm::vec3, glm::vec3) { return 1.f; };
    int cuts = 0, onCar = 0, original = 0, frames = 0;
    float shortest = 100, held = 0;
    for (float t = 0; t < 80; t += 1.f / 60, ++frames) {
        Director::Subject const car{{0, .5f, 100 + 50 * t}, glm::quat(1, 0, 0, 0), {0, 0, 50}};
        auto const shot = director.Film(car, 1.f / 60, open);
        if (shot.cut && frames) { ++cuts; shortest = std::min(shortest, held); held = 0; }
        held += 1.f / 60;
        onCar += shot.onCar;
        original += shot.eye == glm::vec3(12, 6, 400);
        EXPECT_LT(glm::distance(shot.eye, car.position), 175.f);
        EXPECT_LT(glm::distance(shot.target, car.position), 25.f);
    }
    EXPECT_GT(cuts, 12);
    EXPECT_LT(cuts, 40);
    EXPECT_GT(shortest, 1.f);
    EXPECT_GT(onCar, frames / 6);
    EXPECT_LT(onCar, frames * 4 / 5);
    EXPECT_GT(original, 60);
    // A chosen view is kept, and paused time does not cut.
    director.Select(Director::View::Bonnet);
    Director::Subject const car{{0, .5f, 100}, glm::quat(1, 0, 0, 0), {0, 0, 50}};
    (void)director.Film(car, .1f, open);
    for (int i = 0; i < 100; ++i) EXPECT_FALSE(director.Film(car, i % 2 ? 1.f : 0.f, open).cut);
}

#include "../src/Race/Replay/Archive.h"
TEST(ReplayArchive, NamesAndRoundTrip) {
    EXPECT_FALSE(Archive::Valid("../outside"));
    EXPECT_FALSE(Archive::Valid("   "));
    EXPECT_TRUE(Archive::Valid("Hometown lap 2"));
    auto path = std::filesystem::temp_directory_path() / "opennfs-test-roundtrip.rpl";
    Recording source, restored;
    source.Take(At(1));
    source.Advance(.1);
    source.Note({.kind=Sound::Kind::Radio,.words={42},.wordCount=1});
    source.Take(At(3));
    Archive out(path,false,"pc");
    out.Tape(source,1);
    out.Finish();
    EXPECT_THROW(Archive(path,true,"ps"),std::runtime_error);
    Archive in(path,true,"pc");
    in.Tape(restored,1);
    in.Finish();
    EXPECT_FLOAT_EQ(restored.At(.05)[0].position[0].x,2);
    int word=0;
    restored.Sounds(0,.1,[&](auto &s){ word=s.words[0]; });
    EXPECT_EQ(word,42);
    std::filesystem::resize_file(path,20);
    Recording bad;
    EXPECT_THROW(Archive(path,true,"pc").Tape(bad,1),std::exception);
    std::filesystem::remove(path);
}
