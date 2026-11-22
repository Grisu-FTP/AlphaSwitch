#version 300 es
precision highp float;
precision highp int;
// Falling snow: core/render/snow_mesh's columns, camera-relative, in the
// mesh::DetailVertex layout but with its own meanings for two fields.
//
//   aPos    s16 x, y, z, 0      position in 1/1024 block, relative to uOrigin
//   aUv     s16 u, v            1/4096 units -- the sheet repeats, so these run past 1
//   aColour u8  r, g, b, a      the brightness and the fade, straight through
layout(location = 0) in vec4 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aColour;

uniform vec4 uViewProj[4];
uniform vec4 uOrigin;

out vec2 vUv;
out vec4 vColour;

void main()
{
    vec4 p = vec4(aPos.xyz * (uOrigin.w * (1.0 / 1024.0)) + uOrigin.xyz, 1.0);
    gl_Position =
        vec4(dot(uViewProj[0], p), dot(uViewProj[1], p), dot(uViewProj[2], p), dot(uViewProj[3], p));
    vUv = aUv * (1.0 / 4096.0);
    vColour = aColour * (1.0 / 255.0);
}
