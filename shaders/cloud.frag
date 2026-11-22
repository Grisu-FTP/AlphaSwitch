#version 300 es
precision highp float;
precision highp sampler2D;
// clouds.png's alpha cuts the cloud out of the slab; the colour is the world's
// cloud colour times the face shade, at the jar's constant alpha of 0.8.
in vec2 vUv;
in float vShade;
in float vFog;

uniform sampler2D uAtlas;   // clouds.png, bound with the repeating sampler
uniform vec4 uColour;
uniform vec4 uFogColour;
uniform float uAlphaRef;

layout(location = 0) out vec4 outColour;

void main()
{
    vec4 texel = texture(uAtlas, vUv);
    float alpha = texel.a * 0.8;
    if (alpha <= uAlphaRef) {
        discard;
    }
    vec3 lit = texel.rgb * uColour.rgb * vShade;
    outColour = vec4(mix(lit, uFogColour.rgb, vFog), alpha);
}
