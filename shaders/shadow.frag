#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;
// An entity shadow quad: shadow.png's alpha times the quad's own alpha, which
// core/render/shadow_mesh.cpp writes into the vertex's red byte (a1.1.2 sets it
// with glColor4f(1, 1, 1, alpha)). detail.vert supplies vColour, whose own alpha
// is the fog amount. The jar's alpha test (ref 0.1) is applied to the product.
in vec2 vUv;
in vec2 vLight;
in vec4 vColour;

uniform sampler2D uAtlas;
uniform vec4 uFogColour;
uniform float uAlphaRef;

layout(location = 0) out vec4 outColour;

void main()
{
    vec4 texel = texture(uAtlas, vUv);
    float alpha = texel.a * vColour.r;
    if (alpha <= uAlphaRef) {
        discard;
    }
    outColour = vec4(mix(texel.rgb, uFogColour.rgb, vColour.a), alpha);
}
