#version 300 es
precision highp float;
// The sky planes: render/sky's geometry (mesh::DetailVertex at 64 units per
// block), drawn with a rotation-only view so the planes travel with the camera.
// Colour is a uniform -- a1.1.2 fills each plane with one flat colour.
layout(location = 0) in vec4 aPos;

uniform vec4 uMvp[4];
uniform vec4 uFog;

out float vFog;

void main()
{
    vec4 p = vec4(aPos.xyz * (1.0 / 64.0), 1.0);
    vec4 clip = vec4(dot(uMvp[0], p), dot(uMvp[1], p), dot(uMvp[2], p), dot(uMvp[3], p));
    // Pinned to the far plane (depth exactly 1.0) so the sky can be drawn after
    // the opaque terrain with a LEQUAL depth test and only touch the pixels the
    // terrain left empty, instead of being drawn first and overdrawn.
    gl_Position = vec4(clip.xy, clip.w, clip.w);
    vFog = clamp(clip.w * uFog.x + uFog.y, 0.0, 1.0);
}
