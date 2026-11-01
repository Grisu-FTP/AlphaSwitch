#pragma once

// **Where the other end of a link last said an entity is, and the walk there.**
//
// A boat, a cart, a falling block or a lit TNT that another console owns is not
// simulated here: the console running it says where it is, twenty times a
// second, and this one only draws it getting there. The walk is `EntityMinecart`'s method's own
// multiplayer branch -- the one entity in a1.1.2 whose client code moves it
// toward the server's word rather than snapping to it:
//
// In a multiplayer world, while interpolation steps remain, the entity moves 1/steps of the way to the last position the server sent (and turns by the wrapped yaw difference over the same count), the count drops by one, and the position is re-applied. With none left it is simply re-placed where it is. Either way the rest of the normal update is skipped.
//
// with `turnProgress` set to the three increments `gy` hands every entity move.
// It is the walk `EntityOtherPlayerMP` and every animal take too (see
// `RemoteEntities::moveTo`), so a guest sees a cart, a pig and another player
// all lag the host by the same three ticks and none of them stutter.
//
// **The boat borrows it, and that is ours.** `EntityBoat` has no multiplayer branch in
// a1.1.2: a client snaps the boat to each packet and then runs the whole boat
// on top of it -- buoyancy, the wall that breaks it, the planks it drops -- so
// a guest's copy could break against a wall the host's never reached and leave
// items on one screen only. A falling block and a lit TNT are ours outright: no
// a1.1.2 client is ever told about either. All three walk like the cart.

#include "core/util/types.hpp"

namespace mc::entity {

// `gy`'s `a(x, y, z, yaw, pitch, 3)` -- the ticks a move is spread over.
inline constexpr int kServerTrackSteps = 3;

struct ServerTrack {
    // The server's position, which is also what a relative move is relative
    // to: `gy` adds a Rel Entity Move to `serverPosX`, never to where the body
    // has got to, or a body still catching up would fall further behind.
    double x = 0.0, y = 0.0, z = 0.0;
    float yaw = 0.0f;
    // Ticks left to get there.
    int steps = 0;
    // Whether any move has arrived since the spawn. A Vehicle Spawn carries no
    // angles, so the first heading is taken outright rather than turned to --
    // otherwise every boat a guest meets would swing round from north as it
    // appeared.
    bool aimed = false;

    // Here, and nothing owed -- a fresh spawn, or a hand-over in either
    // direction.
    void reset(double px, double py, double pz, float pyaw)
    {
        x = px;
        y = py;
        z = pz;
        yaw = pyaw;
        steps = 0;
        aimed = false;
    }

    // A move from the other end. True for the first one since the spawn,
    // whose heading the caller takes as it is.
    bool aim(double px, double py, double pz, float pyaw)
    {
        const bool first = !aimed;
        x = px;
        y = py;
        z = pz;
        yaw = pyaw;
        steps = kServerTrackSteps;
        aimed = true;
        return first;
    }

    // One tick of the walk: a `1 / steps` share of what is left, the yaw the
    // short way round. False when nothing was owed and the entity stays put.
    bool step(double* px, double* py, double* pz, float* pyaw)
    {
        if (steps <= 0) {
            return false;
        }
        const double share = double(steps);
        *px += (x - *px) / share;
        *py += (y - *py) / share;
        *pz += (z - *pz) / share;
        if (pyaw != nullptr) {
            double turn = double(yaw) - double(*pyaw);
            while (turn < -180.0) {
                turn += 360.0;
            }
            while (turn >= 180.0) {
                turn -= 360.0;
            }
            *pyaw = float(double(*pyaw) + turn / share);
        }
        --steps;
        return true;
    }
};

}  // namespace mc::entity
