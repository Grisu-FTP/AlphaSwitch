#version 300 es
precision highp float;
precision highp sampler2D;
// clouds.png's alpha cuts the cloud out of the slab; the colour is the world's
// cloud colour times the face shade, at the jar's constant alpha of 0.8 --
// faded out towards the grid's edge, which the jar does not do (see
// core/render/cloud_mesh.hpp).
in vec2 vUv;
in float vShade;
in float vFog;
in vec2 vFlat;

uniform sampler2D uAtlas;   // clouds.png, bound with the repeating sampler
uniform vec4 uColour;
uniform vec4 uFogColour;
uniform float uAlphaRef;
// x, y: where the fade starts and ends, horizontal blocks from the eye; z: 1 / (y - x).
uniform vec4 uCloudFade;

layout(location = 0) out vec4 outColour;

void main()
{
    vec4 texel = texture(uAtlas, vUv);
    float alpha = texel.a * 0.8;
    // The alpha test cuts the shape and stays the jar's; the fade only thins
    // what it lets through, and nothing past the fade writes depth.
    float fade = clamp((uCloudFade.y - length(vFlat)) * uCloudFade.z, 0.0, 1.0);
    if (alpha <= uAlphaRef || fade <= 0.0) {
        discard;
    }
    vec3 lit = texel.rgb * uColour.rgb * vShade;
    outColour = vec4(mix(lit, uFogColour.rgb, vFog), alpha * fade);
}
