#version 300 es
precision highp float;
// The sun and the moon: two quads of render/sky's geometry (mesh::DetailVertex
// at 64 units per block), turned by the time of day in uMvp and textured from
// the entity sheet. No fog: renderSky turns it off for everything that turns.
layout(location = 0) in vec4 aPos;
layout(location = 1) in vec2 aUv;   // entity-sheet coordinates, 1/16384 units

uniform vec4 uMvp[4];

out vec2 vUv;

void main()
{
    vec4 p = vec4(aPos.xyz * (1.0 / 64.0), 1.0);
    vec4 clip = vec4(dot(uMvp[0], p), dot(uMvp[1], p), dot(uMvp[2], p), dot(uMvp[3], p));
    // Pinned to the far plane, as sky.vert is and for the same reason.
    gl_Position = vec4(clip.xy, clip.w, clip.w);
    vUv = aUv * (1.0 / 16384.0);
}
