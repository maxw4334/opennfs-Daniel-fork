// Ground outside the main road's limits on a High Stakes ("loose") road is a shortcut, not a wall.
#include "../src/Physics/NFS3/NFS3RoadGeometry.h"
#include <gtest/gtest.h>

using namespace OpenNFS::NFS3;

namespace {
    constexpr Matrix3 kFlat{1, 0, 0, 0, 1, 0, 0, 0, 1};
    RoadPolygon Ground(float left, float right, float from, float to) {
        RoadPolygon polygon;
        polygon.vertices = {{{left, 0, to}, {left, 0, from}, {right, 0, from}, {right, 0, to}}};
        // Whichever winding the road search accepts.
        std::array<FixedVector3, 4> corners;
        for (unsigned i = 0; i < 4; ++i) corners[i] = ToFixed(polygon.vertices[i]);
        if (!ContainsRoadPoint(ToFixed({(left + right) / 2, 0, (from + to) / 2}), corners)) std::swap(polygon.vertices[1], polygon.vertices[3]);
        polygon.frame = kFlat;
        polygon.flags = 1 | 0x80;
        return polygon;
    }
    // A straight road 10 m wide. A shortcut's ground lies 20 to 30 m to the right.
    std::vector<RoadRow> Road(bool loose) {
        std::vector<RoadRow> rows(40);
        for (std::size_t i = 0; i < rows.size(); ++i) {
            auto &row = rows[i];
            float const z = float(i) * 6;
            row.center = ToFixed({0, 0, z});
            row.frame = kFlat;
            row.leftLimit = row.rightLimit = 5;
            row.wallFlags = 0x22;
            row.loose = loose;
            row.polygons.push_back(Ground(-5, 5, z, z + 6));
        }
        rows[10].polygons.push_back(Ground(20, 30, 60, 66));
        return rows;
    }
}

TEST(ShortcutRoad, GroundOutsideTheRoadHoldsTheCar) {
    auto const rows = Road(true);
    auto const contact = QueryRoad({25, 0, 63}, rows, {.row = 10});
    ASSERT_TRUE(contact.onPolygon);
    EXPECT_EQ(contact.polygon, 1);
    Vector3 position{25, 0, 63};
    KeepOnTrack(position, kFlat, {1, .5f, 2}, contact, rows);
    EXPECT_FLOAT_EQ(position.x, 25);
}

TEST(ShortcutRoad, NoGroundStillPutsTheCarBack) {
    for (bool const loose : {false, true}) {
        auto const rows = Road(loose);
        RoadContact contact{.row = 3, .polygon = 0, .onPolygon = true};
        Vector3 position{5.5f, 0, 21};
        KeepOnTrack(position, kFlat, {1, .5f, 2}, contact, rows);
        EXPECT_FLOAT_EQ(position.x, 4);
    }
}

TEST(ShortcutRoad, GroundOfAStretchAlongsideIsFound) {
    auto rows = Road(true);
    // The same ground, but belonging to a row half a lap on.
    rows[36].polygons.push_back(rows[4].polygons[0]);
    rows[36].polygons.back() = Ground(5, 15, 24, 30);
    rows[4].beside = {36};
    auto const contact = QueryRoad({10, 0, 27}, rows, {.row = 4});
    EXPECT_TRUE(contact.onPolygon);
    EXPECT_EQ(contact.outsideEdges, 0u);
    EXPECT_EQ(contact.row, 36u);
}
