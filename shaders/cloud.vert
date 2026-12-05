#version 300 es
precision highp float;
precision highp int;
// The cloud layer: core/render/cloud_mesh's square grid of 8 x 8 texel slabs,
// placed every frame by uniforms exactly as RenderGlobal.renderClouds places them
// (a1.1.2_01, e.c(F)V). Positions are whole cloud units (x, z in texels of 12
// blocks, y in blocks); the camera is the origin, so this takes the sky's
// rotation-only matrix.
//
//   aPos    s16 x, y, z, nudge   nudge bit 0/1/2 = the jar's 1/1024 inset on x/y/z
//   aUv     s16 u, v             HALF texels; the walls sample texel centres
//   aColour u8  shade code, face kind (0 bottom, 1 top, 2 wall), 0, 0
layout(location = 0) in vec4 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aColour;

uniform vec4 uMvp[4];
// x, z: minus the fractional scroll, in cloud units. y: the layer's height
// relative to the eye, in blocks.
uniform vec4 uOrigin;
// x, y: the texel the grid starts on. z, w: skip the bottom / the top faces.
uniform vec4 uCloudUv;
uniform vec4 uFog;

out vec2 vUv;
out float vShade;
out float vFog;
// The fragment's horizontal place relative to the eye, in blocks, for
// cloud.frag's fade. Affine across a face, so interpolating it is exact where
// a per-vertex distance across a 96-block slab would not be.
out vec2 vFlat;

void main()
{
    int nudge = int(aPos.w + 0.5);
    const float kInset = 1.0 / 1024.0;
    float nx = float(nudge & 1);
    float ny = float((nudge >> 1) & 1);
    float nz = float((nudge >> 2) & 1);

    // glScalef(12, 1, 12), applied to the inset along with the rest.
    vec4 p = vec4((aPos.x + uOrigin.x - nx * kInset) * 12.0,
                  aPos.y + uOrigin.y - ny * kInset,
                  (aPos.z + uOrigin.z - nz * kInset) * 12.0, 1.0);
    vec4 clip = vec4(dot(uMvp[0], p), dot(uMvp[1], p), dot(uMvp[2], p), dot(uMvp[3], p));
    vFlat = p.xz;

    float kind = aColour.g;
    bool skipped = (kind < 0.5 && uCloudUv.z > 0.5) || (kind > 0.5 && kind < 1.5 && uCloudUv.w > 0.5);
    gl_Position = skipped ? vec4(2.0, 2.0, 2.0, 1.0) : clip;

    vUv = (aUv * 0.5 + uCloudUv.xy) * (1.0 / 256.0);
    vShade = 1.0 - 0.1 * aColour.r;
    // The same two fogs detail.vert has: linear, or the exponential curve under water.
    float linearFog = clip.w * uFog.x + uFog.y;
    float expFog = 1.0 - exp2(-clip.w * uFog.z);
    vFog = clamp(max(linearFog, expFog), 0.0, 1.0);
}
