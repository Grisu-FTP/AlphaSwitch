#version 300 es
precision highp float;
precision highp int;
// World pass: the 12-byte mesh::WorldVertex, one per cube-face corner.
//
// A port of 3DAlpha's shaders/world.v.pica. Attributes arrive as raw integers
// converted to float, not normalised (glVertexAttribPointer with normalised
// false), so every scale factor below is the same one the PICA shader applies:
//
//   aUv     s16 u, v            cube-atlas coordinates, 1/16384 units
//   aPos    u8  x, y, z, seam   position in the section (0..16), seam index
//   aColour u8  r, g, b, light  face shade, packed (sky << 4) | block light
//
// Light is not baked into the colour: it is a lightmap coordinate, so day and
// night rewrite a 16x16 texture and never a mesh.
layout(location = 0) in vec2 aUv;
layout(location = 1) in vec4 aPos;
layout(location = 2) in vec4 aColour;

// **The view-projection, not the section's own matrix.** A section's model
// matrix is a pure translation, so (VP * T) * p is VP * (p + t) exactly: the
// view-projection is set once for the whole pass and each draw costs four floats
// instead of sixteen.
uniform vec4 uViewProj[4];
// This section's origin, in blocks relative to the origin chunk. w unused.
uniform vec4 uOrigin;
// Linear fog by view distance in x/y (amount = clamp(d * x + y, 0, 1)), or --
// while the head is in water or lava -- the exponential curve in z instead,
// with x/y zeroed. Must agree with detail.vert exactly, or a flower would fade
// at a different rate from the block it stands on. See core/world/view_fog.hpp.
uniform vec4 uFog;
// The eye in the same frame as uOrigin, with w = 1 to measure fog by distance
// from the eye rather than depth along the view axis. The loaded chunks are a
// square, so by depth its edge is visible at a diagonal glance; by distance the
// fog is complete before any edge. w = 0 (unset) keeps the depth measure.
uniform vec4 uEye;
// Merged quads are drawn a fraction of a pixel larger so the corners greedy
// meshing leaves mid-edge cannot open slivers: k = x * distance + y blocks
// along uSeamDir[seam]. See core/mesh/vertex.hpp, "Seams".
uniform vec4 uSeam;
uniform vec4 uSeamDir[30];

out vec2 vUv;
out vec2 vLight;
out vec4 vColour;

void main()
{
    vec4 p = vec4(aPos.xyz + uOrigin.xyz, 1.0);
    float w = max(dot(uViewProj[3], p), 0.0);
    p.xyz += uSeamDir[int(aPos.w)].xyz * (uSeam.x * w + uSeam.y);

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
