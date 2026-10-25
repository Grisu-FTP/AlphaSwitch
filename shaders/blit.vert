#version 300 es
precision highp float;
// The screen-filling quad that puts the off-screen world onto the window.
//
// Four mesh::DetailVertex corners, so this shares the vertex layout every other
// 2D pass here uses. Positions are already in clip space at 1024 units to the
// edge; only x and y are read, and aColour is not bound at all.
//
//   aPos  s16 x, y   clip space, +-1024
//   aUv   s16 u, v   0..16384 across the source
layout(location = 0) in vec4 aPos;
layout(location = 1) in vec2 aUv;

out vec2 vUv;

void main()
{
    gl_Position = vec4(aPos.xy * (1.0 / 1024.0), 0.0, 1.0);
    vUv = aUv * (1.0 / 16384.0);
}
