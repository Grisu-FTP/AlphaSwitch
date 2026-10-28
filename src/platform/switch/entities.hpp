#pragma once

// **Everything in a world that is neither the player nor a block** -- step 7 of
// docs/wiiu-port.md, and the Wii U half of what 3DAlpha's `runGame` keeps as a
// dozen locals around its frame loop.
//
// All of it is core already: `core/entity/*` decides how an animal wanders, how
// far a boat drifts, when a fuse goes off and where a creeper's blast reaches,
// and `core/render/*_mesh` turns each of them into `mesh::DetailVertex`. What
// was missing on this console was the *session* -- something to own the pools,
// tick them in the order the jar ticks them, hand them to the save, and hand
// them to the renderer. That is this class and nothing more; it decides no
// behaviour.
//
// **The order is the jar's and it is not a detail.** `Minecraft.runTick` ->
// `World.tick` -> `World.updateEntities` walks one list, so two pools that
// touch the same cell or the same random resolve the same way every time. The
// order here is `Entities::tick`'s and is the one 3DAlpha's ctr/main.cpp runs,
// with a comment at each step saying what reads what:
//
//   particles, displayTick, drops, falling blocks, paintings, loose vehicles,
//   mobs, primed TNT, the two spawners, the cage tick, sign/cage light, arrows
//
// **Two pools are ticked from outside it**, both because they need the player's
// motion from the *same* tick: a ridden boat or cart (`tickRidden`) and, for
// the pig, nothing at all -- `mv` ignores its rider, so it rides along with the
// other animals and only its seat is read afterwards. See core/entity/rider.hpp.
//
// **A world on a wire spawns nothing.** `spawnsLocally` false is a session on a
// server: the animals, the monsters and the drops all arrive as packets through
// `net::RemoteEntities`, which spawns into this same `MobSystem` -- so the pool
// is shared and only the *spawner* is silent. See core/net/entities.hpp.
//
// **On the heap, and that is not a style choice.** The pools together are a few
// hundred kilobytes and a frame here has 8 KB of stack
// (`-Werror=stack-usage=8192`), so they are members of a heap-allocated session
// object rather than locals. One allocation when a world opens is what the
// streamer already does; what the rule forbids is allocating on a frame, and
// nothing here ever does.

#include "core/entity/arrow.hpp"
#include "core/entity/boat.hpp"
#include "core/entity/falling_block.hpp"
#include "core/entity/item_entity.hpp"
#include "core/entity/minecart.hpp"
#include "core/entity/mob.hpp"
#include "core/entity/mob_spawn.hpp"
#include "core/entity/mob_spawner.hpp"
#include "core/entity/painting.hpp"
#include "core/entity/particle.hpp"
#include "core/entity/persistence.hpp"
#include "core/entity/primed_tnt.hpp"
#include "core/entity/rider.hpp"
#include "core/item/use.hpp"
#include "core/net/entities.hpp"
#include "core/render/world_streamer.hpp"
#include "core/tick/tick_world.hpp"
#include "core/util/aabb.hpp"
#include "core/util/java_random.hpp"
#include "core/world/chunk.hpp"
#include "core/world/sign_store.hpp"

namespace mc::nx {

// **What one frame draws**, borrowed for that frame and owned by `Entities`.
//
// A struct rather than a dozen setters because the renderer wants all of it or
// none: a world that has closed hands over a default-constructed one and every
// pass then draws nothing, which is exactly what the menu needs. See
// `Renderer::setScene`.
struct EntityScene {
    const entity::ParticleSystem* particles = nullptr;
    const entity::ItemEntitySystem* items = nullptr;
    const entity::FallingBlockSystem* fallingBlocks = nullptr;
    const entity::PrimedTntSystem* primedTnt = nullptr;
    const entity::PaintingSystem* paintings = nullptr;
    const entity::ArrowSystem* arrows = nullptr;
    const entity::BoatSystem* boats = nullptr;
    const entity::MinecartSystem* minecarts = nullptr;
    const entity::MobSystem* mobs = nullptr;
    const entity::MobSpawnerStore* spawners = nullptr;
    const world::SignStore* signs = nullptr;

    // **The other people on a server**, whose bipeds ride the mob pass. Null in
    // single player. See core/render/remote_player_mesh.hpp.
    const net::RemoteEntities* players = nullptr;

    // **This console's own body**, set only in the third-person views -- in the
    // first person the player has no body to see but the hand. Drawn with the
    // player's own skin; see `render::buildSelfPlayer`.
    const net::RemotePlayer* self = nullptr;

    // **A minecart's tilt is a property of the rail under it**, so its mesh is
    // the one that needs the world -- see core/render/minecart_mesh.hpp. Null
    // is a scene with no world open, and then nothing is drawn at all.
    const tick::TickWorld* world = nullptr;
};

// **What the counters say**, for the Info page: the same numbers 3DAlpha's
// `Overlay::MobStats` carries, plus the two spawners'. All totals over the
// session, because a single tick's worth of them says nothing -- three spawn
// passes a tick usually find nothing and that is the jar's shape, not a fault.
struct EntityStats {
    int animals = 0;
    int monsters = 0;
    int particles = 0;
    int drops = 0;
    int vehicles = 0;    // boats and carts together
    int searches = 0;    // path-finder searches this session
    int exhausted = 0;   // ...and the ones that ran out of nodes
    int peakSearches = 0;
    i32 spawned = 0;     // monsters the natural spawner placed
    i32 chunksTried = 0;
    int cages = 0;
    i32 cagesFired = 0;
    i32 cagesSpawned = 0;
};

class Entities {
public:
    // `seed` is the session's; each pool takes it xor'd with a constant of its
    // own, so a draw in one cannot shift the stream in another. The constants
    // are 3DAlpha's, which keeps a world opened on either console drawing the
    // same first animal from the same clock.
    explicit Entities(i64 seed);

    // ---- the session -----------------------------------------------------

    // Binds the pools to the streamer's save and installs the tile-entity and
    // column sinks, which is what makes a sign keep its text and a cage keep
    // its mob across an eviction. Called once, as a world opens.
    void begin(render::WorldStreamer& streamer);
    // Takes the sinks back down. The pools themselves outlive it -- `Entities`
    // is destroyed with the session.
    void end(render::WorldStreamer& streamer);

    // ---- the tick --------------------------------------------------------

    // **What the tick needs to know about the player** and nothing else: the
    // pools must not learn what a `Game` is. `hasBody` false is Spectator,
    // which is a position the animals despawn around and nothing a fist can
    // reach.
    struct Player {
        bool hasBody = false;
        bool alive = true;
        // **Whether a monster may hunt them.** False in Creative -- see
        // `entity::MobPlayer::targetable`, which is where the argument is.
        bool targetable = true;
        // The eye, which is the camera's position and the original's `posY`.
        double x = 0.0, y = 0.0, z = 0.0;
        AABB box{};
        // Where a shove and a blast put their push. Null for a player who
        // cannot be moved, which is what Spectator is.
        double* motionX = nullptr;
        double* motionY = nullptr;
        double* motionZ = nullptr;
        // Where damage lands. Unset is a player nothing can hurt.
        entity::PlayerHurt hurt{};
    };

    // The world's own rules, refreshed every tick because the pause menu can
    // change the first of them from inside a world.
    struct Rules {
        int difficulty = 2;
        // False on a server: the spawners are the host's and the packets bring
        // what they made. See the header.
        bool spawnsLocally = true;
        i32 spawnX = 0;
        int spawnY = 64;
        i32 spawnZ = 0;
        i64 worldSeed = 0;
    };

    // One 20 Hz tick of everything in this file, in the jar's order. The caller
    // holds a `WorldStreamer::RenderBracket` around it: a mob's footstep
    // tramples a field, a falling block lands and a blast clears five blocks,
    // and none of it is drawn without one.
    void tick(tick::TickWorld& world, const Player& player, const Rules& rules);

    // **`World`'s method -- a thousand darts at the blocks round the player**, and
    // where almost every particle in quiet play comes from: the torch that
    // smokes, the lava that spits. Part of `tick`; separate only so that the
    // caller who has no camera can leave it out.
    void displayTick(tick::TickWorld& world, double eyeX, double eyeY, double eyeZ);

    // **The vehicle the player is in**, ticked from inside the body loop
    // because it takes that same tick's motion -- `EntityBoat`'s method is
    // the rider's x speed times 0.2 added to the vehicle's. Answers where to
    // put the rider
    // back, invalid when the vehicle has gone (broken, or streamed out from
    // under them), which the caller reads as being thrown clear.
    entity::RiderSeat tickRidden(const tick::TickWorld& world, double riderMotionX,
                                double riderMotionZ);
    // Whether anything is being ridden at all, and what: the pig is the one
    // that is *not* ticked by `tickRidden` -- see the header.
    bool riding() const;
    bool ridingPig() const { return mobs_.riddenIndex() >= 0; }
    // Where a ridden pig ended up, after `tick` has moved it.
    entity::RiderSeat pigSeat() const { return mobs_.seat(); }
    // Gets off all three, and answers where the rider lands -- the vehicle's
    // roof, which is `mountEntity`'s own tail. Invalid when nothing was ridden.
    entity::RiderSeat dismount();

    // ---- the seams -------------------------------------------------------

    // The pools a click may add to, aim at or hit. Filled with everything here,
    // plus `players` when a session is bound.
    item::EntityPools clickTargets();
    // This frame's geometry. `world` is filled by the caller, which is the only
    // one that has it.
    EntityScene scene(const tick::TickWorld* world) const;
    EntityStats stats();

    // **The other people, when there are any.** Bound once a session is up:
    // the remote pool spawns the server's mobs into `mobs_`, so the wire's
    // animals and this console's are one list and one draw call.
    void setSession(net::RemoteEntities* players);
    // **A guest's own painting is a guess** until the host's answer replaces it;
    // see `entity::Painting::predicted`.
    void setPredictPaintings(bool predict) { paintings_.setPredictPlacements(predict); }

    entity::ParticleSystem& particles() { return particles_; }
    entity::ItemEntitySystem& drops() { return drops_; }
    const entity::ItemEntitySystem& drops() const { return drops_; }
    entity::MobSystem& mobs() { return mobs_; }
    const entity::PaintingSystem& paintings() const { return paintings_; }
    entity::MinecartSystem& minecarts() { return minecarts_; }
    world::SignStore& signs() { return signs_; }

private:
    // a method of another original class reaching the arrow pool: a skeleton drew its bow. The one
    // sink `Entities` fills for itself, both ends being in here.
    static void shootArrow(void* ctx, double x, double y, double z, double dx, double dy,
                           double dz, float velocity, float inaccuracy, u32 shooterMob);

    // `World`'s method and `World`'s method -- a tile entity arriving and leaving,
    // which is how a cage gets into the store and how both stores forget a
    // block that was mined. A sign's own entry is made by the placement, which
    // has to be able to refuse the click when the heap is full.
    static void tileEntityAdded(void* ctx, i32 x, int y, i32 z);
    static bool spawnFallingBlock(void* ctx, i32 x, int y, i32 z, u16 block);
    static bool spawnPrimedTnt(void* ctx, i32 x, int y, i32 z, int fuse);
    static void tileEntityRemoved(void* ctx, i32 x, int y, i32 z);
    // The column's three: filling the stores as it arrives, writing them back
    // before it is saved, and forgetting it as it goes.
    static void columnAdopted(void* ctx, const world::ChunkColumn& column);
    static void columnSaving(void* ctx, world::ChunkColumn& column);
    static void columnDropped(void* ctx, i32 chunkX, i32 chunkZ);

    entity::ParticleSystem particles_;
    entity::ItemEntitySystem drops_;
    entity::FallingBlockSystem falling_;
    entity::PrimedTntSystem tnt_;
    tick::TickWorld* sinkWorld_ = nullptr;
    entity::PaintingSystem paintings_;
    entity::ArrowSystem arrows_;
    entity::BoatSystem boats_;
    entity::MinecartSystem minecarts_;
    entity::MobSystem mobs_;

    // The two tile-entity stores. Neither is an entity; both are here because
    // both are session state a column carries and neither belongs to the block
    // array. See core/world/sign_store.hpp.
    entity::MobSpawnerStore cages_;
    world::SignStore signs_;

    net::RemoteEntities* players_ = nullptr;

    // **The an unseeded random generator `World`'s field hands each block**, made once
    // rather than per
    // call: the jar builds a fresh time-seeded one every time and reproduces
    // nothing with it, so what matters is only that it is not the world's.
    JavaRandom displayRand_;
    // The natural spawner's own stream, separate for the reason every pool's
    // is -- a draw made here must not shift what the tick does.
    JavaRandom spawnRand_;

    // The world the arrow sink writes into, set at the top of each `tick`. A
    // skeleton's bow is drawn from inside `mobs_.tick`, which has the world;
    // the sink signature does not carry it.
    tick::TickWorld* shootWorld_ = nullptr;

    entity::SpawnCounters monsterSpawns_;
    entity::MobSpawnerCounters cageCounters_;
};

}  // namespace mc::nx
