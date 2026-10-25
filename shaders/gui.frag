#version 300 es
precision highp float;
precision highp sampler2D;
in vec2 vUv;
in vec4 vColour;

uniform sampler2D uSheet;

layout(location = 0) out vec4 outColour;

void main()
{
    outColour = texture(uSheet, vUv) * vColour;
}
