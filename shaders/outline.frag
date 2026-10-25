#version 300 es
precision highp float;
uniform vec4 uColour;

layout(location = 0) out vec4 outColour;

void main()
{
    outColour = uColour;
}
