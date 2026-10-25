#version 300 es
precision highp float;
// The box around the block under the crosshair: render/outline's twelve line
// segments, floats relative to the origin chunk, drawn in one colour (a1.1.2's
// black at 0.4 alpha).
layout(location = 0) in vec3 aPos;

uniform vec4 uMvp[4];

void main()
{
    vec4 p = vec4(aPos, 1.0);
    gl_Position = vec4(dot(uMvp[0], p), dot(uMvp[1], p), dot(uMvp[2], p), dot(uMvp[3], p));
}
