#version 300 es
precision highp float;
precision highp sampler2D;
// The off-screen world, scaled onto the window. Sampled linearly rather than
// point: the scale is not an integer (720 lines onto 1080 is 1.5), so nearest
// would keep one source row out of every two at a different height from its
// neighbour, which reads as a moving comb across the horizon. The GUI is drawn
// afterwards at the window's own resolution and is not touched by this.
in vec2 vUv;

uniform sampler2D uSource;

layout(location = 0) out vec4 outColour;

void main()
{
    outColour = vec4(texture(uSource, vUv).rgb, 1.0);
}
