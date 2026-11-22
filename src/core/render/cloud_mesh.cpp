// See cloud_mesh.hpp. `RenderGlobal.c(F)V` transcribed.

#include "core/render/cloud_mesh.hpp"

#include <cmath>

namespace mc::render {
namespace {

enum : i16 { kNudgeX = 1, kNudgeY = 2, kNudgeZ = 4 };

struct Writer {
    mesh::DetailVertex* out;
    int max;
    int count = 0;
    bool overflow = false;

    // Positions are whole cloud units; `u2`/`v2` are half texels.
    void vertex(int x, int y, int z, int nudge, int u2, int v2, u8 shade, u8 kind)
    {
        if (count >= max) {
            overflow = true;
            return;
        }
        mesh::DetailVertex& v = out[count++];
        v = {};
        v.x = i16(x);
        v.y = i16(y);
        v.z = i16(z);
        v.face = i16(nudge);
        v.u = i16(u2);
        v.v = i16(v2);
        v.r = shade;
        v.g = kind;
    }
};

}  // namespace

int buildCloudGrid(mesh::DetailVertex* out, int max)
{
    constexpr int kSize = kCloudSlabTexels;  // iload 22
    constexpr int kThick = kCloudThickness;  // fload 5
    constexpr int kRadius = 3;               // iload 23
    Writer w{out, max};

    for (int i26 = -kRadius + 1; i26 <= kRadius; ++i26) {
        for (int i27 = -kRadius + 1; i27 <= kRadius; ++i27) {
            const int f28 = i26 * kSize;  // texels
            const int f29 = i27 * kSize;
            const int u0 = f28 * 2, u8 = (f28 + kSize) * 2;  // half texels
            const int v0 = f29 * 2, v8 = (f29 + kSize) * 2;

            // Underneath, shaded 0.7.
            w.vertex(f28, 0, f29 + kSize, 0, u0, v8, 3, kCloudBottom);
            w.vertex(f28 + kSize, 0, f29 + kSize, 0, u8, v8, 3, kCloudBottom);
            w.vertex(f28 + kSize, 0, f29, 0, u8, v0, 3, kCloudBottom);
            w.vertex(f28, 0, f29, 0, u0, v0, 3, kCloudBottom);

            // The top, full colour, a 1/1024 below the walls' top edge.
            w.vertex(f28, kThick, f29 + kSize, kNudgeY, u0, v8, 0, kCloudTop);
            w.vertex(f28 + kSize, kThick, f29 + kSize, kNudgeY, u8, v8, 0, kCloudTop);
            w.vertex(f28 + kSize, kThick, f29, kNudgeY, u8, v0, 0, kCloudTop);
            w.vertex(f28, kThick, f29, kNudgeY, u0, v0, 0, kCloudTop);

            // -x walls, one texel apart, sampled at the texel's centre; 0.9.
            if (i26 > -1) {
                for (int k = 0; k < kSize; ++k) {
                    const int u = (f28 + k) * 2 + 1;
                    w.vertex(f28 + k, 0, f29 + kSize, 0, u, v8, 1, kCloudWall);
                    w.vertex(f28 + k, kThick, f29 + kSize, 0, u, v8, 1, kCloudWall);
                    w.vertex(f28 + k, kThick, f29, 0, u, v0, 1, kCloudWall);
                    w.vertex(f28 + k, 0, f29, 0, u, v0, 1, kCloudWall);
                }
            }
            // +x walls, a 1/1024 inside the texel's far edge.
            if (i26 <= 1) {
                for (int k = 0; k < kSize; ++k) {
                    const int u = (f28 + k) * 2 + 1;
                    w.vertex(f28 + k + 1, 0, f29 + kSize, kNudgeX, u, v8, 1, kCloudWall);
                    w.vertex(f28 + k + 1, kThick, f29 + kSize, kNudgeX, u, v8, 1, kCloudWall);
                    w.vertex(f28 + k + 1, kThick, f29, kNudgeX, u, v0, 1, kCloudWall);
                    w.vertex(f28 + k + 1, 0, f29, kNudgeX, u, v0, 1, kCloudWall);
                }
            }
            // -z walls; 0.8.
            if (i27 > -1) {
                for (int k = 0; k < kSize; ++k) {
                    const int v = (f29 + k) * 2 + 1;
                    w.vertex(f28, kThick, f29 + k, 0, u0, v, 2, kCloudWall);
                    w.vertex(f28 + kSize, kThick, f29 + k, 0, u8, v, 2, kCloudWall);
                    w.vertex(f28 + kSize, 0, f29 + k, 0, u8, v, 2, kCloudWall);
                    w.vertex(f28, 0, f29 + k, 0, u0, v, 2, kCloudWall);
                }
            }
            if (i27 <= 1) {
                for (int k = 0; k < kSize; ++k) {
                    const int v = (f29 + k) * 2 + 1;
                    w.vertex(f28, kThick, f29 + k + 1, kNudgeZ, u0, v, 2, kCloudWall);
                    w.vertex(f28 + kSize, kThick, f29 + k + 1, kNudgeZ, u8, v, 2, kCloudWall);
                    w.vertex(f28 + kSize, 0, f29 + k + 1, kNudgeZ, u8, v, 2, kCloudWall);
                    w.vertex(f28, 0, f29 + k + 1, kNudgeZ, u0, v, 2, kCloudWall);
                }
            }
        }
    }
    return w.overflow ? 0 : w.count;
}

CloudFrame cloudFrame(double eyeX, double eyeY, double eyeZ, int cloudTicks, float partial)
{
    // The jar, in its own types: the drift is a float product widened into a
    // double sum, and 12.0f is widened before the division.
    const float f2 = float(eyeY);
    double d6 = (eyeX + double((float(cloudTicks) + partial) * 0.03f)) / double(kCloudBlocksPerTexel);
    double d8 = eyeZ / double(kCloudBlocksPerTexel) + 0.33000001311302185;
    const float f10 = 108.0f - f2 + 0.33f;

    // The layer repeats every 2048 cells (256 texels of 8); keep the numbers small.
    d6 -= double(int(std::floor(d6 / 2048.0))) * 2048.0;
    d8 -= double(int(std::floor(d8 / 2048.0))) * 2048.0;

    CloudFrame frame;
    frame.u0 = float(int(std::floor(d6)));
    frame.v0 = float(int(std::floor(d8)));
    frame.offsetX = -float(d6 - double(int(std::floor(d6))));
    frame.offsetZ = -float(d8 - double(int(std::floor(d8))));
    frame.height = f10;
    const float thick = float(kCloudThickness);
    frame.drawBottom = f10 > -thick - 1.0f;
    frame.drawTop = f10 <= thick + 1.0f;
    return frame;
}

}  // namespace mc::render
