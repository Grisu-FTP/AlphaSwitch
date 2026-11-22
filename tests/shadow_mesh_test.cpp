#include "framework.hpp"

#include "core/render/shadow_mesh.hpp"
#include "core/texture/shadow_image.hpp"
#include "scene_world.hpp"

#include <vector>

using namespace mc;
using mc::test::SceneWorld;

namespace {

void floorAt(SceneWorld& scene, int y)
{
    for (i32 x = -6; x <= 6; ++x) {
        for (i32 z = -6; z <= 6; ++z) {
            scene.place(x, y, z, block::BlockId(1), 0);
        }
    }
    scene.lightColumnsFrom(-6, 6, -6, 6, y + 1);
}

}  // namespace

TEST(a_mob_on_a_block_casts_one_clipped_quad)
{
    SceneWorld scene{0, 0};
    floorAt(scene, 63);
    // A zombie-sized caster standing on the floor of block (0, 64, 0).
    render::ShadowCaster caster{0.5, 64.0, 0.5, 0.9f, 0.5f, 1.0f};
    std::vector<mesh::DetailVertex> out(64);
    const int n = render::buildShadow(scene.w(), caster, 0.5, 65.0, 3.0, 0.0, 64.0, 0.0,
                                      out.data(), int(out.size()));
    // Centre y 64.9, size 0.5: only y = 64, and the 1 x 1 square is exactly one block.
    CHECK_EQ(n, 4);
    // alpha = (opacity - (centreY - top) / 2) * 0.5 * brightness, in the red byte.
    const double dsq = 0.0 + 1.0 + 6.25;
    const double alpha = ((1.0 - dsq / 256.0) - 0.9 / 2.0) * 0.5;
    CHECK(std::abs(int(out[0].r) - int(alpha * 255.0 + 0.5)) <= 1);
    // The picture covers the square: (0.5 - 0) / 1 + 0.5 = 1 at the left edge, 0 at the right.
    CHECK_EQ(out[0].u, 16384);
    CHECK_EQ(out[2].u, 0);
    // A 64th above the block's top.
    CHECK_EQ(out[0].y, 16);
}

TEST(shadows_need_light_ground_and_range)
{
    SceneWorld scene{0, 0};
    floorAt(scene, 63);
    std::vector<mesh::DetailVertex> out(256);
    render::ShadowCaster caster{0.5, 64.0, 0.5, 0.9f, 0.7f, 1.0f};

    // Beyond 16 blocks of the camera there is no shadow at all.
    CHECK_EQ(render::buildShadow(scene.w(), caster, 0.5, 64.0, 20.0, 0.0, 64.0, 0.0, out.data(),
                                 256), 0);
    // A caster whose ground is air casts none.
    render::ShadowCaster high{0.5, 70.0, 0.5, 0.9f, 0.7f, 1.0f};
    CHECK_EQ(render::buildShadow(scene.w(), high, 0.5, 70.0, 2.0, 0.0, 64.0, 0.0, out.data(), 256),
             0);
    // A size of 0 is no shadow.
    render::ShadowCaster none{0.5, 64.0, 0.5, 0.9f, 0.0f, 1.0f};
    CHECK_EQ(render::buildShadow(scene.w(), none, 0.5, 64.0, 2.0, 0.0, 64.0, 0.0, out.data(), 256),
             0);
    // A wide shadow straddling blocks is cut into one quad per block under it.
    render::ShadowCaster wide{0.0, 64.0, 0.0, 0.9f, 0.7f, 1.0f};
    CHECK_EQ(render::buildShadow(scene.w(), wide, 0.0, 65.0, 3.0, 0.0, 64.0, 0.0, out.data(), 256),
             4 * 4);
    // Every UV stays inside the picture.
    for (int i = 0; i < 16; ++i) {
        CHECK(out[usize(i)].u >= 0 && out[usize(i)].u <= 16384);
        CHECK(out[usize(i)].v >= 0 && out[usize(i)].v <= 16384);
    }
}

TEST(each_kind_has_the_jars_shadow_size)
{
    CHECK_EQ(render::mobShadowSize(entity::MobType::Pig), 0.7f);
    CHECK_EQ(render::mobShadowSize(entity::MobType::Chicken), 0.3f);
    CHECK_EQ(render::mobShadowSize(entity::MobType::Slime), 0.25f);
    CHECK_EQ(render::mobShadowSize(entity::MobType::Spider), 1.0f);
    CHECK_EQ(render::mobShadowSize(entity::MobType::Zombie), 0.5f);
}

TEST(the_stand_in_shadow_is_a_hard_disc)
{
    std::vector<u8> disc;
    texture::buildDevArtShadow(&disc);
    CHECK_EQ(disc.size(), texture::kShadowSheetBytes);
    CHECK_EQ(disc[(32 * 64 + 32) * 4 + 3], 255);
    CHECK_EQ(disc[3], 0);
}
