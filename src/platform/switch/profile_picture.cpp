#include "platform/switch/profile_picture.hpp"

#include "core/gui/controller_menu.hpp"
#include "platform/switch/log.hpp"

#include <cmath>

#if MC_HAVE_JPEG
#include <turbojpeg.h>
#endif

namespace mc::nx {

namespace {

constexpr int kLarge = gui::kPlayerPictureEdge;
constexpr int kSmall = gui::kBenchPictureEdge;
constexpr int kSheet = kLarge + kSmall;
static_assert(16384 % kSheet == 0, "the two sizes must meet on a whole UV unit");
// The system's pictures are 256 x 256; the bounds are against a nonsense one.
[[maybe_unused]] constexpr int kMaxEdge = 1024;
constexpr int kMaxScale = 16;

// How much of the pixel `away` from the middle is inside a circle of `radius`.
float inside(float away, float radius)
{
    const float cover = radius - away + 0.5f;
    return cover < 0.0f ? 0.0f : (cover > 1.0f ? 1.0f : cover);
}

// `from` averaged down (or repeated up) into an `edge` x `edge` square of `to`,
// and cut round: a dark line `line` wide around it, nothing in the corners.
void scaleInto(const std::vector<u8>& from, int width, int height, std::vector<u8>* to,
               int toWidth, int left, int edge, float line)
{
    const float radius = float(edge) * 0.5f;
    for (int y = 0; y < edge; ++y) {
        const int y0 = y * height / edge;
        const int y1 = y0 + 1 > (y + 1) * height / edge ? y0 + 1 : (y + 1) * height / edge;
        for (int x = 0; x < edge; ++x) {
            const int x0 = x * width / edge;
            const int x1 = x0 + 1 > (x + 1) * width / edge ? x0 + 1 : (x + 1) * width / edge;
            u32 sum[3] = {};
            for (int sy = y0; sy < y1; ++sy) {
                for (int sx = x0; sx < x1; ++sx) {
                    const u8* pixel = &from[usize(sy * width + sx) * 4];
                    sum[0] += pixel[0];
                    sum[1] += pixel[1];
                    sum[2] += pixel[2];
                }
            }
            const u32 count = u32((y1 - y0) * (x1 - x0));
            u8* out = &(*to)[usize(y * toWidth + left + x) * 4];
            for (int c = 0; c < 3; ++c) {
                out[c] = u8((sum[c] + count / 2) / count);
            }
            const float dx = float(x) + 0.5f - radius, dy = float(y) + 0.5f - radius;
            const float away = std::sqrt(dx * dx + dy * dy);
            const float picture = inside(away, radius - line);
            for (int c = 0; c < 3; ++c) {
                out[c] = u8(float(out[c]) * picture + 20.0f * (1.0f - picture));
            }
            out[3] = u8(255.0f * inside(away, radius));
        }
    }
}

}  // namespace

bool ProfilePicture::decode(const std::vector<u8>& jpeg)
{
    pixels_.clear();
    scale_ = 0;
#if MC_HAVE_JPEG
    const tjhandle decoder = tjInitDecompress();
    if (decoder == nullptr) {
        return false;
    }
    int width = 0, height = 0, sampling = 0, colours = 0;
    bool ok = tjDecompressHeader3(decoder, jpeg.data(), (unsigned long)jpeg.size(), &width,
                                  &height, &sampling, &colours) == 0
              && width > 0 && height > 0 && width <= kMaxEdge && height <= kMaxEdge;
    if (ok) {
        pixels_.resize(usize(width) * usize(height) * 4);
        ok = tjDecompress2(decoder, jpeg.data(), (unsigned long)jpeg.size(), pixels_.data(), width,
                           0, height, TJPF_RGBA, 0) == 0;
    }
    if (!ok) {
        logPrintf("profile picture: %d x %d, %s", width, height, tjGetErrorStr2(decoder));
        pixels_.clear();
    }
    tjDestroy(decoder);
    width_ = width;
    height_ = height;
    return ok;
#else
    (void)jpeg;
    return false;
#endif
}

void ProfilePicture::prepare(int scale)
{
    if (!valid() || scale == scale_ || scale < 1 || scale > kMaxScale) {
        return;
    }
    scale_ = scale;
    const int edge = kSheet * scale;
    std::vector<u8> sheet(usize(edge) * usize(edge) * 4);
    scaleInto(pixels_, width_, height_, &sheet, edge, 0, kLarge * scale, float(scale));
    scaleInto(pixels_, width_, height_, &sheet, edge, kLarge * scale, kSmall * scale,
              float(scale));
    texture_.destroy();
    if (texture_.create(edge, edge)) {
        texture_.upload(sheet.data());
    }
}

void ProfilePicture::draw(GuiDraw& gui, GuiDraw::List* list, int x, int y, int edge) const
{
    gui.quad(list, &texture_, GuiDraw::Blend::Alpha, x, y, edge, edge, edge == kSmall ? kLarge : 0,
             0, edge, edge, kSheet, kSheet);
}

}  // namespace mc::nx
