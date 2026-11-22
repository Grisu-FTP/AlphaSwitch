#pragma once

// Camera matrices for the Wii U renderer: row-major mc::Mat4 (clip = M * p),
// GL clip space (-w <= z <= w), which is GX2's default and what the frustum is
// built against (ClipRange::NegativeOneToOne).
//
// Angles are a1.1.2's, in degrees: yaw 0 looks toward +Z (south) and grows
// clockwise seen from above, pitch is positive looking down. The look vector
// is Entity.getLook's: (-sin yaw cos pitch, -sin pitch, cos yaw cos pitch).

#include "core/util/math.hpp"

#include <cmath>

namespace mc::nx {

inline Mat4 multiply(const Mat4& a, const Mat4& b)
{
    Mat4 r;
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j]
                        + a.m[i][3] * b.m[3][j];
        }
    }
    return r;
}

inline Mat4 perspective(float fovYDegrees, float aspect, float nearPlane, float farPlane)
{
    const float f = 1.0f / std::tan(fovYDegrees * (3.14159265358979f / 360.0f));
    Mat4 r;
    r.m[0][0] = f / aspect;
    r.m[1][1] = f;
    r.m[2][2] = (farPlane + nearPlane) / (nearPlane - farPlane);
    r.m[2][3] = 2.0f * farPlane * nearPlane / (nearPlane - farPlane);
    r.m[3][2] = -1.0f;
    return r;
}

// The view from `eye` along a1.1.2's yaw/pitch. `eye` is in whatever space the
// caller draws in -- relative to the origin chunk for the world, zero for the
// sky, whose planes travel with the camera.
inline Mat4 lookView(Vec3 eye, float yawDegrees, float pitchDegrees)
{
    constexpr float kDeg = 3.14159265358979f / 180.0f;
    const float sy = std::sin(yawDegrees * kDeg), cy = std::cos(yawDegrees * kDeg);
    const float sp = std::sin(pitchDegrees * kDeg), cp = std::cos(pitchDegrees * kDeg);
    const Vec3 f{-sy * cp, -sp, cy * cp};
    // right = normalize(f x up) with up = +Y, which is (-f.z, 0, f.x) / |.|;
    // |.| = cos pitch, so dividing it out leaves the yaw alone.
    const Vec3 r{-cy, 0.0f, -sy};
    const Vec3 u{r.y * f.z - r.z * f.y, r.z * f.x - r.x * f.z, r.x * f.y - r.y * f.x};
    Mat4 m;
    m.m[0][0] = r.x; m.m[0][1] = r.y; m.m[0][2] = r.z; m.m[0][3] = -dot(r, eye);
    m.m[1][0] = u.x; m.m[1][1] = u.y; m.m[1][2] = u.z; m.m[1][3] = -dot(u, eye);
    m.m[2][0] = -f.x; m.m[2][1] = -f.y; m.m[2][2] = -f.z; m.m[2][3] = dot(f, eye);
    m.m[3][3] = 1.0f;
    return m;
}

// **`EntityRenderer.setupViewBobbing`** -- the walk's sway. In the jar it is
// `glTranslatef(sin(w*PI)*a*0.5, -|cos(w*PI)*a|, 0)`, a roll of `sin(w*PI)*a*3`,
// a pitch of `|cos(w*PI + 0.2)*a|*5` and a further pitch of `tilt`, made after
// the hurt lean and before the camera's own turn: an eye-space transform applied
// after the view, so it premultiplies `lookView` like `hurtCameraEffect` does.
// `walk` is the interpolated distance walked, `d + (d - prevD) * partial`, `amp` the smoothed
// cameraYaw amplitude and `tilt` the smoothed cameraPitch.
inline Mat4 bobCameraEffect(float walk, float amp, float tilt)
{
    constexpr float kPi = 3.14159265358979f;
    constexpr float kDeg = kPi / 180.0f;
    const float tx = std::sin(walk * kPi) * amp * 0.5f;
    const float ty = -std::fabs(std::cos(walk * kPi) * amp);
    const float roll = std::sin(walk * kPi) * amp * 3.0f * kDeg;
    const float pitch = std::fabs(std::cos(walk * kPi + 0.2f) * amp) * 5.0f * kDeg + tilt * kDeg;
    const float cr = std::cos(roll), sr = std::sin(roll);
    const float cp = std::cos(pitch), sp = std::sin(pitch);

    // T * Rz(roll) * Rx(pitch), multiplied out.
    Mat4 m;
    m.m[0][0] = cr;  m.m[0][1] = -sr * cp; m.m[0][2] = sr * sp;  m.m[0][3] = tx;
    m.m[1][0] = sr;  m.m[1][1] = cr * cp;  m.m[1][2] = -cr * sp; m.m[1][3] = ty;
    m.m[2][0] = 0.0f; m.m[2][1] = sp;      m.m[2][2] = cp;       m.m[2][3] = 0.0f;
    m.m[3][3] = 1.0f;
    return m;
}

// **`EntityRenderer.hurtCameraEffect`** -- the lean the world takes when the
// player is hit, and the slow roll it takes when they die. In the jar it is
// three `glRotatef` calls made *before* the camera's own pitch and yaw, and GL
// composes those left to right, so they end up outermost: an eye-space rotation
// applied after the view. Hence a matrix that premultiplies `lookView`.
//
//     if (health <= 0) glRotatef(40 - 8000 / (deathTime + partial + 200), 0, 0, 1);
//     glRotatef(-attackedAtYaw, 0, 1, 0);
//     glRotatef(-roll,          0, 0, 1);
//     glRotatef( attackedAtYaw, 0, 1, 0);
//
// The two `attackedAtYaw` turns are what make the lean point away from whatever
// did the hitting rather than always to the same side. The death roll is not
// turned by it and is a plain roll to one side; the two compose, because in the
// jar a player who dies to a hit is still inside that hit's `hurtTime`.
//
// Both angles arrive already negated for `Rz`, which is what `Game::camera`
// does -- the jar's two calls turn opposite ways.
inline Mat4 hurtCameraEffect(float deathRollDegrees, float rollDegrees, float attackedAtYaw)
{
    constexpr float kDeg = 3.14159265358979f / 180.0f;
    const float sa = std::sin(attackedAtYaw * kDeg), ca = std::cos(attackedAtYaw * kDeg);
    const float sr = std::sin(-rollDegrees * kDeg), cr = std::cos(-rollDegrees * kDeg);

    // Ry(-a) * Rz(-roll) * Ry(a), multiplied out: the middle roll is what tilts,
    // the outer pair only choose the axis it tilts around.
    Mat4 ry;  // Ry(a)
    ry.m[0][0] = ca;  ry.m[0][2] = sa;
    ry.m[1][1] = 1.0f;
    ry.m[2][0] = -sa; ry.m[2][2] = ca;
    ry.m[3][3] = 1.0f;

    Mat4 rz;  // Rz(-roll)
    rz.m[0][0] = cr; rz.m[0][1] = -sr;
    rz.m[1][0] = sr; rz.m[1][1] = cr;
    rz.m[2][2] = 1.0f;
    rz.m[3][3] = 1.0f;

    Mat4 ryInverse;  // Ry(-a)
    ryInverse.m[0][0] = ca;  ryInverse.m[0][2] = -sa;
    ryInverse.m[1][1] = 1.0f;
    ryInverse.m[2][0] = sa;  ryInverse.m[2][2] = ca;
    ryInverse.m[3][3] = 1.0f;

    Mat4 hurt = multiply(ryInverse, multiply(rz, ry));
    if (deathRollDegrees == 0.0f) {
        return hurt;
    }
    const float sd = std::sin(-deathRollDegrees * kDeg), cd = std::cos(-deathRollDegrees * kDeg);
    Mat4 death;
    death.m[0][0] = cd; death.m[0][1] = -sd;
    death.m[1][0] = sd; death.m[1][1] = cd;
    death.m[2][2] = 1.0f;
    death.m[3][3] = 1.0f;
    // The jar makes the death turn first, so it is the outer one.
    return multiply(death, hurt);
}


}  // namespace mc::nx
