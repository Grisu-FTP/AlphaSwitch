#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;
// Texel x face shade x lightmap, then the fade to the fog colour. shaders/detail.frag
// is this file again, as it was when the shaders were compiled in pairs.
in vec2 vUv;
in vec2 vLight;
in vec4 vColour;

uniform sampler2D uAtlas;
uniform sampler2D uLightmap;
uniform vec4 uFogColour;
// a1.1.2's glAlphaFunc(GL_GREATER, ref): a fragment at or under it is dropped.
// Negative turns the test off.
uniform float uAlphaRef;

layout(location = 0) out vec4 outColour;

void main()
{
    vec4 texel = texture(uAtlas, vUv);
    if (texel.a <= uAlphaRef) {
        discard;
    }
    vec3 lit = texel.rgb * vColour.rgb * texture(uLightmap, vLight).rgb;
    outColour = vec4(mix(lit, uFogColour.rgb, vColour.a), texel.a);
}
