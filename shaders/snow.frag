#version 300 es
precision highp float;
precision highp sampler2D;
// snow.png times the column's colour, with the jar's alpha test (ref 0.1) on the
// product. No fog: EntityRenderer turns it off for the snow.
in vec2 vUv;
in vec4 vColour;

uniform sampler2D uAtlas;   // snow.png, bound with the repeating sampler
uniform float uAlphaRef;

layout(location = 0) out vec4 outColour;

void main()
{
    vec4 c = texture(uAtlas, vUv) * vColour;
    if (c.a <= uAlphaRef) {
        discard;
    }
    outColour = c;
}
