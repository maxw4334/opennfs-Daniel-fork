#include "../src/Race/Replay/Director.h"
#include "../src/Race/Replay/Recording.h"
#include "../src/Race/Replay/Library.h"
#include "../src/Race/SkidMarkSystem.h"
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

TEST(Replay, FileBringsBackWhatWasRecorded) {
    Recording tape;
    for (int i = 0; i < 50; ++i) {
        CarMoment car;
        car.position[0] = {1000.f + float(i), 2, -3000};
        car.rotation[0] = glm::angleAxis(.05f * float(i), glm::vec3(0, 1, 0));
        car.position[3] = car.position[0] + glm::vec3(.8f, -.4f, 1.3f);
        car.gear = -1;
        car.emergency = i % 2;
        car.kmh = 123.5f;
        tape.Advance(1. / 32);
        tape.Take({car, {}});
    }
    tape.Note({.kind = Sound::Kind::Radio, .words = {7, 8, 9}, .wordCount = 3});
    Archive out;
    tape.Exchange(out);
    Archive in(out.Bytes());
    Recording back;
    back.Exchange(in);
    EXPECT_EQ(in.Left(), 0u);
    EXPECT_DOUBLE_EQ(back.Begin(), tape.Begin());
    EXPECT_DOUBLE_EQ(back.End(), tape.End());
    EXPECT_EQ(back.Cars(), 2u);
    auto const a = tape.At(1.01)[0], b = back.At(1.01)[0];
    EXPECT_EQ(a.position[0], b.position[0]);
    EXPECT_LT(glm::distance(a.position[3], b.position[3]), 5e-4f);
    EXPECT_GT(std::abs(glm::dot(a.rotation[0], b.rotation[0])), .999999f);
    EXPECT_EQ(b.gear, -1);
    EXPECT_EQ(a.emergency, b.emergency);
    int heard = 0;
    back.Sounds(0, 100, [&](Sound const &s) { ++heard; EXPECT_EQ(s.words[2], 9u); });
    EXPECT_EQ(heard, 1);
    // Cut short anywhere it is refused, not read past its end.
    for (std::size_t size = 0; size < out.Bytes().size(); size += 13) {
        Archive cut(std::vector<std::uint8_t>(out.Bytes().begin(), out.Bytes().begin() + std::ptrdiff_t(size)));
        Recording none;
        EXPECT_THROW(none.Exchange(cut), std::runtime_error);
    }
}

TEST(Replay, LibraryNamesSavesRenamesAndDeletes) {
    auto const folder = std::filesystem::temp_directory_path() / ("onfs-replays-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Library const library(folder);
    EXPECT_TRUE(library.List().empty());
    Header header;
    header.name = "Best run: ../Hometown?";
    header.saved = "2026-12-24 10:00";
    header.track = "trk000";
    header.cast = {{3, "diab", "You"}};
    header.competitors = 1;
    EXPECT_EQ(library.Save(header, {1, 2, 3}), header.name);
    EXPECT_EQ(library.Save(header, {4}), header.name + " (2)"); // never over an older one
    header.name = "CON";
    header.saved = "2026-12-24 11:00";
    library.Save(header, {5});
    auto list = library.List();
    ASSERT_EQ(list.size(), 3u);
    EXPECT_EQ(list[0].header.name, "CON");
    EXPECT_EQ(list[1].header.track, "trk000");
    for (auto const &entry : list) EXPECT_EQ(entry.path.parent_path(), folder);
    EXPECT_EQ(library.Rename(list[1], "Bridge jump"), "Bridge jump");
    list = library.List();
    ASSERT_EQ(list.size(), 3u);
    auto const renamed = std::ranges::find(list, "Bridge jump", [](auto const &e) { return e.header.name; });
    ASSERT_NE(renamed, list.end());
    auto const bytes = Library::Read(renamed->path);
    EXPECT_EQ(bytes.back(), 3); // the race itself is untouched
    library.Remove(*renamed);
    std::ofstream(folder / "junk.onfsreplay") << "not a replay";
    EXPECT_EQ(library.List().size(), 2u);
    std::filesystem::remove_all(folder);
}

TEST(Replay, NewSkidMarkTouchesOnlyItsOwnBlock) {
    std::vector<OpenNFS::SkidMarkSystem::Mark> marks;
    for (unsigned i = 0; i < 6000; ++i) {
        OpenNFS::SkidMarkSystem::Mark mark;
        mark.block = i / 100 % 10;
        mark.quad.startOpacity = std::uint8_t(i % 251);
        mark.quad.start.left.x = float(i % 50);
        marks.push_back(mark);
    }
    OpenNFS::SkidMarkSystem shown, fresh;
    shown.Show(marks, 5000, 10);
    auto const revisions = [&] { std::vector<std::uint64_t> r; for (auto const &b : shown.OriginalBlocks()) r.push_back(b.revision); return r; };
    auto const before = revisions();
    shown.Show(marks, 5001, 10);
    auto const after = revisions();
    for (std::size_t b = 0; b < 10; ++b) EXPECT_EQ(before[b] != after[b], b == marks[5000].block);
    // However it gets there, the picture at a time is the same: the same marks, oldest to newest.
    auto const picture = [](OpenNFS::SkidMarkSystem const &system, std::size_t b) {
        std::vector<int> out;
        auto const &block = system.OriginalBlocks()[b];
        for (std::size_t k = 0; k < block.count; ++k) {
            auto const &m = block.marks[(block.next + block.marks.size() - block.count + k) % block.marks.size()];
            out.push_back(m.startOpacity << 16 | (m.textureAndRepeats & 15) << 12 | m.positions[0][0] / 256);
        }
        return out;
    };
    for (std::size_t to : {5900, 5850, 300, 4000, 3999, 0, 1}) {
        shown.Show(marks, to, 10);
        OpenNFS::SkidMarkSystem once;
        once.Show(marks, to, 10);
        for (std::size_t b = 0; b < 10; ++b) EXPECT_EQ(picture(shown, b), picture(once, b)) << to << " block " << b;
    }
}

#include "../src/Race/Replay/Scenery.h"
TEST(Replay, SceneryHidesTheCarExceptThroughItsHoles) {
    LibOpenNFS::Track track;
    LibOpenNFS::TrackTextureAsset leaves(7, 2, 1, std::vector<uint8_t>{90, 60, 20, 255, 0, 0, 0, 0}); // left half leaves, right half a hole
    leaves.maxU = leaves.maxV = .995f;
    track.trackTextureAssets.emplace(7, leaves);
    std::vector<glm::vec3> const corners{{-4, 0, 30}, {4, 0, 30}, {4, 8, 30}, {-4, 0, 30}, {4, 8, 30}, {-4, 8, 30}};
    std::vector<glm::vec2> const uvs{{0, 0}, {.995f, 0}, {.995f, .995f}, {0, 0}, {.995f, .995f}, {0, .995f}};
    LibOpenNFS::TrackGeometry const geometry(corners, std::vector<glm::vec3>(6), uvs, std::vector<uint32_t>(6, 7), std::vector<uint32_t>{0, 1, 2, 3, 4, 5},
                                               std::vector<glm::vec4>(6), glm::vec3(0));
    track.globalObjects.emplace_back(1, LibOpenNFS::EntityType::GLOBAL, geometry);
    Scenery const scenery(track);
    EXPECT_NEAR(scenery.Free({-2, 3, 0}, {-2, 3, 60}), .5f, .01f);
    EXPECT_FLOAT_EQ(scenery.Free({2, 3, 0}, {2, 3, 60}), 1.f);
    EXPECT_FLOAT_EQ(scenery.Free({-2, 3, 0}, {-2, 3, 20}), 1.f);
    EXPECT_FLOAT_EQ(scenery.Free({-9, 3, 0}, {-9, 3, 60}), 1.f);
}

TEST(Replay, LowCeilingMovesHighCameraBehindCar) {
    Director director({}, {});
    director.Select(Director::View::Above);
    Director::Subject const car{{0,0,0}, glm::quat(1,0,0,0), {0,0,40}};
    auto shot = director.Film(car, .016f, [](glm::vec3, glm::vec3 end) { return end.y > 4.f ? .2f : 1.f; });
    EXPECT_LT(shot.eye.y, 4.f);
    EXPECT_LT(shot.eye.z, -5.f);
}
