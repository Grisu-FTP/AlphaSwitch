#pragma once

// The Switch's graphics layer: an OpenGL ES 3.0 context on libnx's EGL, and the
// handful of GPU objects the renderer is built from -- textures, an off-screen
// target, programs, and vertex buffers that quads are drawn out of.
//
// This replaces the Wii U port's a field of another original class, which was GX2. The shape is the same
// on purpose, so that `renderer`, `gui_draw` and `menu_preview` read as they did:
//
//   * **A texture is a CPU copy and a GL object.** `row()` and `flush()` are
//     what they were. There is no tiling to choose and no cache to flush; the
//     driver swizzles on upload.
//   * **Quads are still quads.** GLES has no quad primitive, so `drawQuads`
//     draws a shared static index buffer (two triangles a quad) over the
//     caller's vertices. Core's meshes are untouched.
//   * **State is set through `gfx::`**, in the vocabulary GX2's setters used
//     (depth, cull, blend), because the passes in the renderer each set all of
//     it and a GL state machine that remembered the last pass would be a bug
//     waiting for a refactor.
//
// Everything here must be called on the thread that owns the context -- the
// main thread. Memory handed to the core's `VboPool` is ordinary CPU memory with
// a GL buffer behind it; the GL half is created on the first flush, so
// `allocate` and `release` themselves are safe from anywhere.

#include "core/gui/sheet.hpp"
#include "core/render/vbo_pool.hpp"
#include "core/util/types.hpp"

#include <GLES3/gl3.h>

#include <memory>

namespace mc::nx {

void* gpuAlloc(usize bytes, usize alignment);
void gpuFree(void* pointer);

// The three vertex formats every draw in the game uses, with the attribute
// locations the shaders declare. `Detail` is `mesh::DetailVertex` (16 bytes:
// position and face as four s16, uv as two s16, colour and light as four u8),
// `World` is `mesh::WorldVertex` (12 bytes) and `Line` is three floats.
enum class VertexLayout { World, Detail, Line };

usize strideOf(VertexLayout layout);

enum class Primitive { Quads, Triangles, Lines };

// A texture sampled with nearest filtering and clamping, linear and clamped, or
// nearest and repeating.
enum class Sampler { Nearest, Linear, Repeat };

struct TexelRect {
    int x = 0, y = 0, width = 0, height = 0;
};

// An RGBA8 texture, written by the CPU a row at a time and sampled by the GPU.
class Texture final : public gui::Sheet {
public:
    // Kept so call sites read as they did; a GL texture has no tiling to choose.
    enum class Tiling { Linear, Tiled };

    ~Texture() override { destroy(); }
    Texture() = default;

    bool create(int width, int height) override { return create(width, height, Tiling::Linear); }
    bool create(int width, int height, Tiling tiling);
    void destroy() override;

    // Tightly packed RGBA bytes, top row first -- the layout core/texture
    // produces.
    void upload(const u8* rgba) override;
    // A pointer to row `y` for writing in place; call flush() afterwards.
    u8* row(int y) override;
    void flush() override;
    // flush() for a band of rows.
    void flushRows(int y, int rows);
    // flush() for some rectangles, for the animated tiles, which are a few small
    // places far apart in their sheet, twenty times a second.
    void flushRects(const TexelRect* rects, int count);

    GLuint id() const { return id_; }
    bool valid() const override { return id_ != 0; }
    int width() const override { return width_; }
    int height() const override { return height_; }

    // **Who this is and how often it has changed**, for whoever keeps a copy of
    // it somewhere else (gui_feed.hpp): `serial` is never given out twice, not
    // even to the same object created again, and `version` goes up with each
    // flush. `pixels` is what was flushed last, tightly packed.
    u32 serial() const { return serial_; }
    u32 version() const { return version_; }
    const u8* pixels() const { return pixels_; }

private:
    GLuint id_ = 0;
    int width_ = 0;
    int height_ = 0;
    u32 serial_ = 0;
    u32 version_ = 0;
    u8* pixels_ = nullptr;
};
// For the screens in core/gui, which own a few.
inline std::unique_ptr<gui::Sheet> makeTexture()
{
    return std::make_unique<Texture>();
}

// An off-screen colour + depth pair the world is drawn into and then sampled out
// of as a texture -- 3DAlpha's `docs/3ds-performance.md` section 6's resolution scale. A
// target whose size already matches the display is not created, and the renderer
// draws straight into the window as it always did.
class RenderTarget {
public:
    ~RenderTarget() { destroy(); }

    bool create(int width, int height);
    void destroy();

    bool valid() const { return fbo_ != 0; }
    int width() const { return width_; }
    int height() const { return height_; }

    // Points the GPU at this target and clears it.
    void bind(const float clearColour[4]);

    GLuint texture() const { return colour_; }

private:
    GLuint fbo_ = 0;
    GLuint colour_ = 0;
    GLuint depth_ = 0;
    int width_ = 0;
    int height_ = 0;
};

// A linked shader program and the uniforms the renderer sets by name.
struct Program {
    GLuint id = 0;
    bool valid() const { return id != 0; }
};

// Compiles and links `vertex` and `fragment` (GLSL ES 3.00 source). False with
// the driver's log in the console log. The program's samplers are assigned to
// units here: `uAtlas`, `uSheet` and `uSource` to unit 0, `uLightmap` to 1.
bool buildProgram(Program* program, const char* vertex, const char* fragment, const char* name);
void destroyProgram(Program* program);
// The location of uniform `name`, or -1.
GLint uniformOf(const Program& program, const char* name);

// A vertex buffer the CPU writes into and the GPU draws from, in two parities so
// the buffer the GPU may still be reading is never the one being written. A buffer
// written several times a frame, once for every view of a split screen, has two for
// each (`ensureCopies`).
class VertexStore {
public:
    ~VertexStore() { destroy(); }

    static constexpr int kMaxCopies = 8;

    bool create(usize bytes);
    void destroy();
    // More of them, kept from then on. False without the memory: those there were stay.
    bool ensureCopies(int copies);

    void* data(int parity) const { return cpu_[parity]; }
    GLuint buffer(int parity) const { return gl_[parity]; }
    // Sends the first `bytes` of `parity`'s copy to the GPU.
    void upload(int parity, usize bytes);
    bool valid() const { return cpu_[0] != nullptr; }

private:
    bool add(int copy, usize bytes);

    void* cpu_[kMaxCopies] = {};
    GLuint gl_[kMaxCopies] = {};
    int copies_ = 0;
    usize bytes_ = 0;
};

// A place in a GL buffer a draw reads from.
struct BufferRef {
    GLuint buffer = 0;
    usize offset = 0;  // bytes from the start of the buffer
};

// **VboPool's allocator: one arena, one GL buffer.** The section meshes of a
// world are thousands of small blocks that come and go as the player walks, and
// a GL buffer object apiece -- a `glGenBuffers`, a `glBufferData` and a driver
// allocation each, sixteen of them a frame while terrain streams in -- was where
// the frame went. Here the pool's whole budget is a single CPU array and a single
// GL buffer made once; a block is a range of both, `allocate` and `release` are a
// first-fit free list, and `flush` is one `glBufferSubData` into the right range.
// Blocks are 64-byte aligned, as `Texture` and `VertexStore` are.
//
// `allocate` and `release` may be called from any thread (the free list is
// locked); the GL half -- creating the buffer, `flush` -- is the main thread's.
class GlVboAllocator final : public render::VboAllocator {
public:
    // The arena is made the first time a block is asked for, `arenaBytes` big. A
    // request it cannot place is answered with null, which the pool reads as
    // "this tier is full" and answers by evicting.
    explicit GlVboAllocator(usize arenaBytes) : arenaBytes_(arenaBytes) {}
    ~GlVboAllocator() override;

    // Gives the arena a new size. Only while nothing is allocated from it -- the
    // pool has been shut down -- and on the main thread: the CPU array and the GL
    // buffer are dropped and made again, lazily, at the new size.
    void resize(usize arenaBytes);
    usize arenaBytes() const { return arenaBytes_; }
    // The arena has been made, and is no longer to be had from the heap.
    bool made() const;

    void* allocate(usize bytes, render::VboTier tier) override;
    void release(void* pointer, usize bytes, render::VboTier tier) override;
    void flush(void* pointer, usize bytes, render::VboTier tier) override;

    // The buffer and byte offset a pointer `allocate` returned is drawn from.
    BufferRef refOf(const void* pooled) const;

private:
    struct Range {
        usize offset;
        usize size;
    };
    struct State;
    State* state();
    const State* state() const;

    usize arenaBytes_;
    State* state_ = nullptr;
};

// **Ordinary blocks, one GL buffer each**, for the menu preview's handful of
// long-lived vertex buffers -- a shape the arena would only fragment.
class GlBlockAllocator final : public render::VboAllocator {
public:
    void* allocate(usize bytes, render::VboTier tier) override;
    void release(void* pointer, usize bytes, render::VboTier tier) override;
    void flush(void* pointer, usize bytes, render::VboTier tier) override;
};

// The GL buffer behind a pointer `GlBlockAllocator::allocate` returned, or 0.
GLuint bufferOf(const void* pooled);
// Sends `bytes` at byte `offset` of a block to its GL buffer, creating the
// buffer on first use. `GlBlockAllocator::flush` is this at offset zero.
void flushPooled(void* pooled, usize offset, usize bytes);

namespace gfx {

// Brings the context up on the default window and creates the objects every pass
// shares (the quad index buffer, the samplers, the vertex array). False with a
// reason in the log.
bool init();
void shutdown();

// The window's size in pixels: 1280 x 720 handheld, 1920 x 1080 docked (Switch 2:
// 1920 x 1080 handheld, the TV's output size docked, 3840 x 2160 at 4K). Updated
// by `pollSize`.
int width();
int height();
// Whether the console is docked right now.
bool docked();
// Re-reads the console's operation mode and, when the window has to change size,
// rebuilds its buffers at the new one; true when the size changed. The context is
// released for a moment, so this belongs between frames.
bool pollSize();
// The frame caps and the docked world height, as the options hold them: `dockedFps` and
// `handheldFps` are 30, 60, 90 or 120, and `dockedRenderHeight` is 0 (native), 2160 (4K) or a
// lower line count. Only the Switch 2 has a 120 Hz display mode; elsewhere this does
// nothing. Docked, the console pairs the resolution with the refresh rate -- 4K is 60 only
// -- so a 120 cap is overridden to 60 on a 4K TV while 4K (or native on it) is wanted.
// Safe to call on every settings change; it is also redone when the console is docked or
// undocked.
void setFrameSettings(int dockedFps, int dockedRenderHeight, int handheldFps);
// Presents the frame.
void swap();

// Binds the window itself as the render target, with a viewport over all of it.
void bindWindow();
// Clears colour and depth of the current target.
void clear(float r, float g, float b, float a);

void viewport(int x, int y, int w, int h);
// Clips drawing to a rectangle given with y measured from the *top* of a target
// `targetHeight` tall -- the GUI's convention, which GL's bottom-left origin is not.
void scissor(int x, int y, int w, int h, int targetHeight);
void scissorOff();
// `clear`, of the scissor's rectangle and no more.
void clearScissored(float r, float g, float b, float a);
// Clears the depth buffer alone.
void clearDepth();
void depthRange(float nearValue, float farValue);
// `glPolygonOffset(factor, units)` for filled polygons; (0, 0) turns it off.
void polygonOffset(float factor, float units);

enum class Compare { Always, Less, LessEqual };
void depth(bool test, bool write, Compare compare);
// Back faces culled when `cullBack`; counter-clockwise is front either way.
void cull(bool cullBack);
// Blending off.
void blendOff();
// Colour writes on or off for all four channels: the cloud layer's depth-only pass.
void colourMask(bool on);
// Blending on, as `glBlendFuncSeparate`.
void blend(GLenum srcRgb, GLenum dstRgb, GLenum srcAlpha, GLenum dstAlpha);
// Blending on, with `alpha` for everything drawn whatever its texel's own is.
void blendConstant(float alpha);
void lineWidth(float pixels);

void use(const Program& program);
// `texture` on `unit` with `sampler`.
void bindTexture(int unit, GLuint texture, Sampler sampler);

// Draws `count` vertices starting at vertex `first` of `buffer`, whose contents
// are in `layout`, `byteOffset` bytes into it. For quads `count` is a multiple of
// four.
void draw(GLuint buffer, VertexLayout layout, Primitive primitive, u32 first, u32 count,
          usize byteOffset = 0);

// **Many draws out of one buffer, with the vertex state set once.** A world pass
// is five hundred or so draws that differ only in a uniform and where in the
// arena they start; `draw` above rebinds the buffer and re-points every attribute
// for each, and in Mesa that validation, not the GPU, was the frame. `bindVertices`
// does it once and `drawQuadsFrom` is then an indexed draw with a base vertex --
// `baseVertex` is the absolute index in the buffer's vertex array of the first
// vertex, so a block at byte `b` of the arena whose range starts at vertex `v` is
// `b / stride + v`. False from `canBaseVertex` (OpenGL ES older than 3.2, or no
// entry point) means use `draw`.
bool canBaseVertex();
void bindVertices(GLuint buffer, VertexLayout layout);
void drawQuadsFrom(u32 baseVertex, u32 count);

// Uniform setters for the program last passed to `use`.
void uniform4(GLint location, const float* values, int vec4s);
void uniform1(GLint location, float value);

}  // namespace gfx
}  // namespace mc::nx
