#version 300 es
precision highp float;
precision highp sampler2D;
// sun.png and moon.png straight through, for a GL_ONE, GL_ONE blend: their
// black adds nothing, and alpha is not read -- a1.1.2 has the alpha test off here.
in vec2 vUv;

uniform sampler2D uAtlas;

layout(location = 0) out vec4 outColour;

void main()
{
    outColour = vec4(texture(uAtlas, vUv).rgb, 1.0);
}
