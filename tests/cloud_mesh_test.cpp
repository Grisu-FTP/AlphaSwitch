#include "framework.hpp"

#include "core/render/cloud_mesh.hpp"
#include "core/world/daylight.hpp"

#include <cmath>
#include <vector>

using namespace mc;

TEST(cloud_grid_is_the_jars_36_slabs)
{
    std::vector<mesh::DetailVertex> grid(render::kCloudGridVertices);
    const int n = render::buildCloudGrid(grid.data(), int(grid.size()));
    CHECK_EQ(n, render::kCloudGridVertices);
    CHECK_EQ(n, 3360);
    CHECK_EQ(render::buildCloudGrid(grid.data(), 100), 0);

    int bottoms = 0, tops = 0, walls = 0;
    for (int i = 0; i < n; i += 4) {
        const u8 kind = grid[usize(i)].g;
        bottoms += kind == render::kCloudBottom;
        tops += kind == render::kCloudTop;
        walls += kind == render::kCloudWall;
        for (int k = 1; k < 4; ++k) {
            CHECK_EQ(grid[usize(i + k)].g, kind);
        }
    }
    CHECK_EQ(bottoms, 36);
    CHECK_EQ(tops, 36);
    CHECK_EQ(walls, 768);
    CHECK_EQ(grid[0].x, -16);
    CHECK_EQ(grid[0].z, -8);
    CHECK_EQ(grid[0].u, -32);
    CHECK_EQ(grid[0].v, -16);
    CHECK_EQ(grid[0].r, 3);
    CHECK_EQ(grid[4].y, 4);
    CHECK_EQ(grid[4].face, 2);
}

TEST(cloud_frame_scrolls_and_wraps_like_the_jar)
{
    render::CloudFrame f = render::cloudFrame(0.0, 70.0, 0.0, 0, 0.0f);
    CHECK_EQ(f.u0, 0.0f);
    CHECK_EQ(f.v0, 0.0f);
    CHECK(std::fabs(f.offsetZ + 0.33f) < 1e-6f);
    CHECK(std::fabs(f.height - (108.0f - 70.0f + 0.33f)) < 1e-4f);
    CHECK(f.drawBottom);
    CHECK(!f.drawTop);

    f = render::cloudFrame(12.0, 70.0, 0.0, 0, 0.0f);
    CHECK_EQ(f.u0, 1.0f);
    CHECK(std::fabs(f.offsetX) < 1e-6f);
    f = render::cloudFrame(0.0, 70.0, 0.0, 400, 0.0f);
    CHECK_EQ(f.u0, 1.0f);
    f = render::cloudFrame(12.0 * 2048.0 + 12.0, 70.0, 0.0, 0, 0.0f);
    CHECK_EQ(f.u0, 1.0f);

    CHECK(!render::cloudFrame(0.0, 114.0, 0.0, 0, 0.0f).drawBottom);
    CHECK(render::cloudFrame(0.0, 112.0, 0.0, 0, 0.0f).drawBottom);
    CHECK(!render::cloudFrame(0.0, 100.0, 0.0, 0, 0.0f).drawTop);
    CHECK(render::cloudFrame(0.0, 104.0, 0.0, 0, 0.0f).drawTop);
}

TEST(cloud_colour_is_white_by_day_and_dim_blue_grey_at_night)
{
    const world::SkyColour noon = world::cloudColour(6000);
    CHECK(std::fabs(noon.r - 1.0f) < 1e-5f);
    CHECK(std::fabs(noon.g - 1.0f) < 1e-5f);
    CHECK(std::fabs(noon.b - 1.0f) < 1e-5f);
    const world::SkyColour night = world::cloudColour(18000);
    CHECK(std::fabs(night.r - 0.1f) < 1e-5f);
    CHECK(std::fabs(night.g - 0.1f) < 1e-5f);
    CHECK(std::fabs(night.b - 0.15f) < 1e-5f);
}
