#version 300 es
precision highp float;
in float vFog;

uniform vec4 uColour;
uniform vec4 uFogColour;

layout(location = 0) out vec4 outColour;

void main()
{
    outColour = vec4(mix(uColour.rgb, uFogColour.rgb, vFog), 1.0);
}
