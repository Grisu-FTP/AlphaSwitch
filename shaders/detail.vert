#version 300 es
precision highp float;
precision highp int;
// Detail and translucent passes: the 16-byte mesh::DetailVertex, for every
// block that is not a plain cube (flowers, torches, fluids, stairs, ...).
// A port of 3DAlpha's shaders/detail.v.pica; lighting, texturing and fog must
// match world.vert exactly or a flower is lit differently from its block.
//
//   aPos    s16 x, y, z, face   position in 1/1024 block, 0..16384
//   aUv     s16 u, v            terrain-atlas coordinates, 1/16384 units
//   aColour u8  r, g, b, light
layout(location = 0) in vec4 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aColour;

// The view-projection and the per-draw origin, split for the reason
// world.vert's own comment gives: a draw costs four floats, not sixteen.
uniform vec4 uViewProj[4];
// xyz is the draw's origin in blocks, relative to the origin chunk. **w says
// how a position is counted.** A positive w is the size of one unit as a
// multiple of the 1/1024 the format's name promises: 1 for every mesher and
// overlay, whatever a menu preview asks. **Zero is the entity encoding**
// (core/render/entity_units.hpp), which every entity pass writes:
// 1/1024 of a block out to 16 blocks, then 1/256 to 48 and 1/64 to 176, so the
// entity passes reach a1.1.2's draw distances -- a zombie at 64 blocks, a
// spider at 79. Each corner is decoded on its own, so a box that straddles a
// boundary is still straight. See Renderer::setOrigin.
uniform vec4 uOrigin;
// Linear fog in x/y (amount = clamp(d * x + y, 0, 1)), or -- while the head is
// in water or lava -- the exponential curve in z instead, with x/y zeroed so
// the max below picks it up exclusively. See core/world/view_fog.hpp and
// Renderer::setFog.
uniform vec4 uFog;
// The eye in the same frame as uOrigin, with w = 1 to measure fog by distance
// from the eye rather than depth along the view axis. The loaded chunks are a
// square, so by depth its edge is visible at a diagonal glance; by distance the
// fog is complete before any edge. w = 0 (unset) keeps the depth measure.
uniform vec4 uEye;

out vec2 vUv;
out vec2 vLight;
out vec4 vColour;

void main()
{
    vec3 blocks;
    if (uOrigin.w > 0.0) {
        blocks = aPos.xyz * (uOrigin.w * (1.0 / 1024.0));
    } else {
        vec3 lo = clamp(aPos.xyz, -16384.0, 16384.0);
        vec3 mid = clamp(aPos.xyz, -24576.0, 24576.0);
        blocks = lo * (1.0 / 1024.0) + (mid - lo) * (1.0 / 256.0) + (aPos.xyz - mid) * (1.0 / 64.0);
    }
    vec4 p = vec4(blocks + uOrigin.xyz, 1.0);
    gl_Position =
        vec4(dot(uViewProj[0], p), dot(uViewProj[1], p), dot(uViewProj[2], p), dot(uViewProj[3], p));

    vUv = aUv * (1.0 / 16384.0);
    float sky = floor(aColour.w * (1.0 / 16.0));
    float block = aColour.w - sky * 16.0;
    vLight = (vec2(block, sky) + 0.5) * (1.0 / 16.0);

    float fogDistance = uEye.w > 0.5 ? length(p.xyz - uEye.xyz) : gl_Position.w;
    float linearFog = fogDistance * uFog.x + uFog.y;
    float expFog = 1.0 - exp2(-fogDistance * uFog.z);
    vColour = vec4(aColour.rgb * (1.0 / 255.0), clamp(max(linearFog, expFog), 0.0, 1.0));
}
