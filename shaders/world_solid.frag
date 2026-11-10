#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;
// shaders/world.frag without the alpha test, for cube faces whose tile has no holes:
// a `discard` anywhere in a program costs that program early depth rejection.
in vec2 vUv;
in vec2 vLight;
in vec4 vColour;

uniform sampler2D uAtlas;
uniform sampler2D uLightmap;
uniform vec4 uFogColour;
layout(location = 0) out vec4 outColour;

void main()
{
    vec4 texel = texture(uAtlas, vUv);
    vec3 lit = texel.rgb * vColour.rgb * texture(uLightmap, vLight).rgb;
    outColour = vec4(mix(lit, uFogColour.rgb, vColour.a), texel.a);
}
