#include "platform/switch/gpu.hpp"

#include "platform/switch/log.hpp"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <switch.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

namespace mc::nx {

void* gpuAlloc(usize bytes, usize alignment)
{
    if (alignment < sizeof(void*)) {
        alignment = sizeof(void*);
    }
    // C11 `aligned_alloc` wants a size that is a multiple of the alignment.
    const usize rounded = (bytes + alignment - 1) / alignment * alignment;
    return std::aligned_alloc(alignment, rounded);
}

void gpuFree(void* pointer)
{
    std::free(pointer);
}

usize strideOf(VertexLayout layout)
{
    switch (layout) {
    case VertexLayout::World:
        return 12;
    case VertexLayout::Detail:
        return 16;
    case VertexLayout::Line:
        return 12;
    }
    return 16;
}

// ---------------------------------------------------------------------------
// Texture
// ---------------------------------------------------------------------------

bool Texture::create(int width, int height, Tiling)
{
    destroy();
    if (width <= 0 || height <= 0) {
        return false;
    }
    pixels_ = static_cast<u8*>(std::calloc(usize(width) * usize(height), 4));
    if (pixels_ == nullptr) {
        return false;
    }
    width_ = width;
    height_ = height;
    static u32 made = 0;  // textures are the main thread's
    serial_ = ++made;
    version_ = 0;
    glGenTextures(1, &id_);
    glBindTexture(GL_TEXTURE_2D, id_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels_);
    return true;
}

void Texture::destroy()
{
    if (id_ != 0) {
        glDeleteTextures(1, &id_);
    }
    std::free(pixels_);
    pixels_ = nullptr;
    id_ = 0;
    width_ = 0;
    height_ = 0;
}

u8* Texture::row(int y)
{
    return pixels_ + usize(y) * usize(width_) * 4;
}

void Texture::upload(const u8* rgba)
{
    std::memcpy(pixels_, rgba, usize(width_) * usize(height_) * 4);
    flush();
}

void Texture::flush()
{
    flushRows(0, height_);
}

void Texture::flushRows(int y, int rows)
{
    if (id_ == 0) {
        return;
    }
    const int first = y > 0 ? y : 0;
    const int last = first + rows < height_ ? first + rows : height_;
    if (last <= first) {
        return;
    }
    ++version_;
    glBindTexture(GL_TEXTURE_2D, id_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, first, width_, last - first, GL_RGBA, GL_UNSIGNED_BYTE,
                    row(first));
}

void Texture::flushRects(const TexelRect* rects, int count)
{
    if (id_ == 0 || count <= 0) {
        return;
    }
    ++version_;
    glBindTexture(GL_TEXTURE_2D, id_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, width_);
    for (int i = 0; i < count; ++i) {
        const TexelRect& r = rects[i];
        glTexSubImage2D(GL_TEXTURE_2D, 0, r.x, r.y, r.width, r.height, GL_RGBA, GL_UNSIGNED_BYTE,
                        row(r.y) + usize(r.x) * 4);
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

// ---------------------------------------------------------------------------
// RenderTarget
// ---------------------------------------------------------------------------

bool RenderTarget::create(int width, int height)
{
    destroy();
    glGenTextures(1, &colour_);
    glBindTexture(GL_TEXTURE_2D, colour_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glGenRenderbuffers(1, &depth_);
    glBindRenderbuffer(GL_RENDERBUFFER, depth_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
    glGenFramebuffers(1, &fbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colour_, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth_);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        logPrintf("gpu: %dx%d target incomplete (0x%x)", width, height, unsigned(status));
        destroy();
        return false;
    }
    width_ = width;
    height_ = height;
    return true;
}

void RenderTarget::destroy()
{
    if (fbo_ != 0) {
        glDeleteFramebuffers(1, &fbo_);
    }
    if (colour_ != 0) {
        glDeleteTextures(1, &colour_);
    }
    if (depth_ != 0) {
        glDeleteRenderbuffers(1, &depth_);
    }
    fbo_ = colour_ = depth_ = 0;
    width_ = height_ = 0;
}

void RenderTarget::bind(const float clearColour[4])
{
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    gfx::viewport(0, 0, width_, height_);
    gfx::clear(clearColour[0], clearColour[1], clearColour[2], clearColour[3]);
}

// ---------------------------------------------------------------------------
// Programs
// ---------------------------------------------------------------------------

namespace {

GLuint compile(GLenum type, const char* source, const char* name)
{
    const GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = {};
        glGetShaderInfoLog(shader, sizeof(log) - 1, nullptr, log);
        logPrintf("gpu: %s %s shader: %s", name, type == GL_VERTEX_SHADER ? "vertex" : "fragment",
                  log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

}  // namespace

bool buildProgram(Program* program, const char* vertex, const char* fragment, const char* name)
{
    destroyProgram(program);
    const GLuint vs = compile(GL_VERTEX_SHADER, vertex, name);
    const GLuint fs = compile(GL_FRAGMENT_SHADER, fragment, name);
    if (vs == 0 || fs == 0) {
        glDeleteShader(vs);
        glDeleteShader(fs);
        return false;
    }
    const GLuint id = glCreateProgram();
    glAttachShader(id, vs);
    glAttachShader(id, fs);
    glLinkProgram(id);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(id, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = {};
        glGetProgramInfoLog(id, sizeof(log) - 1, nullptr, log);
        logPrintf("gpu: %s did not link: %s", name, log);
        glDeleteProgram(id);
        return false;
    }
    program->id = id;
    glUseProgram(id);
    for (const char* sampler : {"uAtlas", "uSheet", "uSource"}) {
        const GLint at = glGetUniformLocation(id, sampler);
        if (at >= 0) {
            glUniform1i(at, 0);
        }
    }
    const GLint lightmap = glGetUniformLocation(id, "uLightmap");
    if (lightmap >= 0) {
        glUniform1i(lightmap, 1);
    }
    return true;
}

void destroyProgram(Program* program)
{
    if (program->id != 0) {
        glDeleteProgram(program->id);
    }
    program->id = 0;
}

GLint uniformOf(const Program& program, const char* name)
{
    return glGetUniformLocation(program.id, name);
}

// ---------------------------------------------------------------------------
// VertexStore
// ---------------------------------------------------------------------------

bool VertexStore::add(int copy, usize bytes)
{
    cpu_[copy] = gpuAlloc(bytes, 64);
    if (cpu_[copy] == nullptr) {
        return false;
    }
    std::memset(cpu_[copy], 0, bytes);
    glGenBuffers(1, &gl_[copy]);
    glBindBuffer(GL_ARRAY_BUFFER, gl_[copy]);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(bytes), nullptr, GL_STREAM_DRAW);
    return true;
}

bool VertexStore::create(usize bytes)
{
    destroy();
    for (int i = 0; i < 2; ++i) {
        if (!add(i, bytes)) {
            destroy();
            return false;
        }
    }
    copies_ = 2;
    bytes_ = bytes;
    return true;
}

bool VertexStore::ensureCopies(int copies)
{
    while (copies_ > 0 && copies_ < copies && copies_ < kMaxCopies) {
        if (!add(copies_, bytes_)) {
            return false;
        }
        ++copies_;
    }
    return copies_ == 0 || copies_ >= copies;  // one that was never made needs none
}

void VertexStore::destroy()
{
    for (int i = 0; i < kMaxCopies; ++i) {
        gpuFree(cpu_[i]);
        cpu_[i] = nullptr;
        if (gl_[i] != 0) {
            glDeleteBuffers(1, &gl_[i]);
        }
        gl_[i] = 0;
    }
    copies_ = 0;
    bytes_ = 0;
}

void VertexStore::upload(int parity, usize bytes)
{
    if (cpu_[parity] == nullptr || bytes == 0) {
        return;
    }
    if (bytes > bytes_) {
        bytes = bytes_;
    }
    glBindBuffer(GL_ARRAY_BUFFER, gl_[parity]);
    glBufferSubData(GL_ARRAY_BUFFER, 0, GLsizeiptr(bytes), cpu_[parity]);
}

// ---------------------------------------------------------------------------
// The pool's allocator
// ---------------------------------------------------------------------------

namespace {

// Sits in front of every block the pool is handed, so the draw can find the GL
// buffer from the pointer it already holds without a lookup.
struct PoolHeader {
    GLuint buffer;
    u32 capacity;
    u32 pad[14];
};
static_assert(sizeof(PoolHeader) == 64, "the header keeps the vertices 64-byte aligned");

PoolHeader* headerOf(void* pooled)
{
    return reinterpret_cast<PoolHeader*>(static_cast<u8*>(pooled) - sizeof(PoolHeader));
}

std::mutex gDeadMutex;
std::vector<GLuint> gDeadBuffers;

void reapBuffers()
{
    std::lock_guard<std::mutex> lock(gDeadMutex);
    if (!gDeadBuffers.empty()) {
        glDeleteBuffers(GLsizei(gDeadBuffers.size()), gDeadBuffers.data());
        gDeadBuffers.clear();
    }
}

}  // namespace

void* GlBlockAllocator::allocate(usize bytes, render::VboTier)
{
    void* base = gpuAlloc(bytes + sizeof(PoolHeader), 64);
    if (base == nullptr) {
        return nullptr;
    }
    PoolHeader* header = static_cast<PoolHeader*>(base);
    header->buffer = 0;
    header->capacity = u32(bytes);
    return static_cast<u8*>(base) + sizeof(PoolHeader);
}

void GlBlockAllocator::release(void* pointer, usize, render::VboTier)
{
    if (pointer == nullptr) {
        return;
    }
    PoolHeader* header = headerOf(pointer);
    if (header->buffer != 0) {
        std::lock_guard<std::mutex> lock(gDeadMutex);
        gDeadBuffers.push_back(header->buffer);
    }
    gpuFree(header);
}

void GlBlockAllocator::flush(void* pointer, usize bytes, render::VboTier)
{
    flushPooled(pointer, 0, bytes);
}

void flushPooled(void* pooled, usize offset, usize bytes)
{
    reapBuffers();
    PoolHeader* header = headerOf(pooled);
    if (header->buffer == 0) {
        glGenBuffers(1, &header->buffer);
        glBindBuffer(GL_ARRAY_BUFFER, header->buffer);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(header->capacity), nullptr, GL_STATIC_DRAW);
    } else {
        glBindBuffer(GL_ARRAY_BUFFER, header->buffer);
    }
    if (offset >= header->capacity) {
        return;
    }
    if (offset + bytes > header->capacity) {
        bytes = header->capacity - offset;
    }
    glBufferSubData(GL_ARRAY_BUFFER, GLintptr(offset), GLsizeiptr(bytes),
                    static_cast<u8*>(pooled) + offset);
}

// ---------------------------------------------------------------------------
// The arena
// ---------------------------------------------------------------------------

struct GlVboAllocator::State {
    std::mutex lock;
    u8* cpu = nullptr;
    GLuint buffer = 0;
    std::vector<Range> free;  // sorted by offset, never adjacent
    bool failed = false;
};

namespace {

// 192 bytes is the least common multiple of 64 (the cache line the blocks keep),
// 12 (`mesh::WorldVertex`) and 16 (`mesh::DetailVertex`): a block starts on a whole
// vertex of either format, which is what lets a draw name it by vertex index
// (`gfx::drawQuadsFrom`) instead of by a byte offset it has to re-point the
// attributes at.
constexpr usize kArenaAlign = 192;

usize roundUp(usize bytes)
{
    return (bytes + kArenaAlign - 1) / kArenaAlign * kArenaAlign;
}

}  // namespace

GlVboAllocator::State* GlVboAllocator::state()
{
    if (state_ == nullptr) {
        state_ = new State();
    }
    return state_;
}

const GlVboAllocator::State* GlVboAllocator::state() const
{
    return state_;
}

bool GlVboAllocator::made() const
{
    if (state_ == nullptr) {
        return false;
    }
    std::lock_guard<std::mutex> guard(state_->lock);
    return state_->cpu != nullptr;
}

void GlVboAllocator::resize(usize arenaBytes)
{
    arenaBytes_ = arenaBytes;
    if (state_ == nullptr) {
        return;
    }
    gpuFree(state_->cpu);
    state_->cpu = nullptr;
    if (state_->buffer != 0) {
        glDeleteBuffers(1, &state_->buffer);
        state_->buffer = 0;
    }
    state_->free.clear();
    state_->failed = false;
}

GlVboAllocator::~GlVboAllocator()
{
    if (state_ != nullptr) {
        gpuFree(state_->cpu);
        if (state_->buffer != 0) {
            glDeleteBuffers(1, &state_->buffer);
        }
        delete state_;
    }
}

void* GlVboAllocator::allocate(usize bytes, render::VboTier)
{
    State* s = state();
    std::lock_guard<std::mutex> guard(s->lock);
    if (s->cpu == nullptr) {
        if (s->failed) {
            return nullptr;
        }
        s->cpu = static_cast<u8*>(gpuAlloc(arenaBytes_, 64));
        if (s->cpu == nullptr) {
            s->failed = true;
            return nullptr;
        }
        s->free.push_back(Range{0, arenaBytes_ / kArenaAlign * kArenaAlign});
    }
    const usize need = roundUp(bytes);
    for (usize i = 0; i < s->free.size(); ++i) {
        Range& range = s->free[i];
        if (range.size < need) {
            continue;
        }
        const usize at = range.offset;
        range.offset += need;
        range.size -= need;
        if (range.size == 0) {
            s->free.erase(s->free.begin() + long(i));
        }
        return s->cpu + at;
    }
    return nullptr;
}

void GlVboAllocator::release(void* pointer, usize bytes, render::VboTier)
{
    State* s = state_;
    if (s == nullptr || pointer == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> guard(s->lock);
    const usize offset = usize(static_cast<u8*>(pointer) - s->cpu);
    const usize size = roundUp(bytes);
    // Insert in offset order, then merge with the neighbours either side.
    usize at = 0;
    while (at < s->free.size() && s->free[at].offset < offset) {
        ++at;
    }
    s->free.insert(s->free.begin() + long(at), Range{offset, size});
    if (at + 1 < s->free.size() && s->free[at].offset + s->free[at].size == s->free[at + 1].offset) {
        s->free[at].size += s->free[at + 1].size;
        s->free.erase(s->free.begin() + long(at) + 1);
    }
    if (at > 0 && s->free[at - 1].offset + s->free[at - 1].size == s->free[at].offset) {
        s->free[at - 1].size += s->free[at].size;
        s->free.erase(s->free.begin() + long(at));
    }
}

void GlVboAllocator::flush(void* pointer, usize bytes, render::VboTier)
{
    State* s = state_;
    if (s == nullptr || pointer == nullptr || bytes == 0) {
        return;
    }
    if (s->buffer == 0) {
        glGenBuffers(1, &s->buffer);
        glBindBuffer(GL_ARRAY_BUFFER, s->buffer);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(arenaBytes_), nullptr, GL_DYNAMIC_DRAW);
    } else {
        glBindBuffer(GL_ARRAY_BUFFER, s->buffer);
    }
    const usize offset = usize(static_cast<u8*>(pointer) - s->cpu);
    glBufferSubData(GL_ARRAY_BUFFER, GLintptr(offset), GLsizeiptr(bytes), pointer);
}

BufferRef GlVboAllocator::refOf(const void* pooled) const
{
    const State* s = state_;
    BufferRef ref;
    if (s == nullptr || pooled == nullptr) {
        return ref;
    }
    ref.buffer = s->buffer;
    ref.offset = usize(static_cast<const u8*>(pooled) - s->cpu);
    return ref;
}

GLuint bufferOf(const void* pooled)
{
    if (pooled == nullptr) {
        return 0;
    }
    return reinterpret_cast<const PoolHeader*>(static_cast<const u8*>(pooled) - sizeof(PoolHeader))
        ->buffer;
}

// ---------------------------------------------------------------------------
// gfx
// ---------------------------------------------------------------------------

namespace gfx {
namespace {

EGLDisplay gDisplay = EGL_NO_DISPLAY;
EGLContext gContext = EGL_NO_CONTEXT;
EGLSurface gSurface = EGL_NO_SURFACE;
EGLConfig gConfig = nullptr;
int gWidth = 1280;
int gHeight = 720;
// A width there was no memory for, so `pollSize` does not ask for it every frame.
int gRefusedWidth = 0;
// The surface's own size, as EGL reports it; 0 until the first surface.
int gAskedWidth = 0, gAskedHeight = 0;  // what the window last asked for
int gSurfaceWidth = 0;
int gSurfaceHeight = 0;
// What `setFrameSettings` last asked for: the frame cap docked and in the hand, and the
// world's render height docked (0 native, 2160 = 4K). The Switch 2 re-sends the frame rate
// with every new surface and whenever the console is docked or undocked.
int gDockedFps = 60;
int gHandheldFps = 60;
int gDockedRenderHeight = 0;

GLuint gQuadIndices = 0;
using DrawElementsBaseVertexFn = void (*)(GLenum, GLsizei, GLenum, const void*, GLint);
DrawElementsBaseVertexFn gDrawElementsBaseVertex = nullptr;
GLuint gVao = 0;
GLuint gSamplers[3] = {};

// The most quads one draw may carry. A section's cube mesh tops out near
// twelve thousand; the GUI batches at most sixteen thousand vertices.
constexpr u32 kMaxQuads = 1u << 16;

#ifdef __SWITCH2__
bool gDocked = false;   // the operation mode the frame rate was last worked out for
bool gTvIs4k = false;   // the TV's default resolution was above 1080p at some point

void noteTv()
{
    s32 w = 0, h = 0;
    if (R_SUCCEEDED(appletGetDefaultDisplayResolution(&w, &h)) && w > 1920 && h > 1080) {
        gTvIs4k = true;
    }
}

// The frame rate this mode really asks for.
//
// Handheld it is the handheld row, as set. **Docked the console picks the resolution to go
// with the refresh rate**: 60 stays at the TV's 4K, 120 moves the output to a 1080p 120 Hz
// mode (the dock has no 4K 120), and the window follows. So on a 4K TV a 120 limit is only
// honoured when the player did not ask for 4K, and "native" counts as asking for it: native
// is "whatever the dock selected", which is 4K for as long as the TV is set to it.
int effectiveFrameLimit()
{
    if (appletGetOperationMode() != AppletOperationMode_Console) {
        return gHandheldFps;
    }
    if (gDockedFps <= 60) {
        return gDockedFps;
    }
    noteTv();
    const bool wants4k = gDockedRenderHeight >= 2160 || (gDockedRenderHeight == 0 && gTvIs4k);
    return wants4k ? 60 : gDockedFps;
}

// Pushes the frame rate to the window. 120 asks VI2 for its 120 Hz mode; 60 presents every
// 60 Hz refresh.
void applyFrameLimit()
{
    gDocked = appletGetOperationMode() == AppletOperationMode_Console;
    // 90 and 120 need the 120 Hz mode (90 paces evenly only with VRR); 30 and 60
    // divide 60 and stay on the 60 Hz mode.
    const int limit = effectiveFrameLimit();
    const bool fast = limit > 60;
    const u32 at60 = limit == 30 ? 30u : 60u;
    const Result result = nwindowSetFrameRates(nwindowGetDefault(), u32(limit), at60, fast);
    logPrintf("gpu: frame rate %d (%s asked %d)", limit, gDocked ? "docked" : "handheld",
              gDocked ? gDockedFps : gHandheldFps);
    if (R_FAILED(result)) {
        logPrintf("gpu: frame rate %d refused (0x%x)", limit, unsigned(result));
    }
}
#endif

void sizeForMode(int* w, int* h)
{
#ifdef __SWITCH2__
    // Handheld is the 1080p panel and docked the TV's output size (4K at 4K),
    // both set once in `init`; the window reports the one for the current mode.
    u32 width = 0, height = 0;
    if (R_SUCCEEDED(nwindowGetDimensions(nwindowGetDefault(), &width, &height)) && width > 0
        && height > 0) {
        *w = int(width);
        *h = int(height);
        return;
    }
#endif
    const bool docked = appletGetOperationMode() == AppletOperationMode_Console;
    *w = docked ? 1920 : 1280;
    *h = docked ? 1080 : 720;
}

// The swap chain for a `w` x `h` window, made current. Mesa allocates its buffers
// here and they keep this size for the surface's whole life.
bool openSurface(int w, int h)
{
    NWindow* window = nwindowGetDefault();
#ifndef __SWITCH2__
    // On the Switch 2 the window already has a size for each mode (`init`).
    const Result result = nwindowSetDimensions(window, u32(w), u32(h));
    if (R_FAILED(result)) {
        logPrintf("gpu: the window refused %dx%d (0x%x)", w, h, unsigned(result));
        return false;
    }
#endif
    gSurface = eglCreateWindowSurface(gDisplay, gConfig, window, nullptr);
    if (gSurface == EGL_NO_SURFACE) {
        logPrintf("gpu: no %dx%d window surface (%d)", w, h, int(eglGetError()));
        return false;
    }
    eglMakeCurrent(gDisplay, gSurface, gSurface, gContext);
    {
        // What the swap chain really is, which is what the viewport has to match.
        EGLint realW = 0, realH = 0;
        eglQuerySurface(gDisplay, gSurface, EGL_WIDTH, &realW);
        eglQuerySurface(gDisplay, gSurface, EGL_HEIGHT, &realH);
        logPrintf("gpu: surface %dx%d", int(realW), int(realH));
        gAskedWidth = w;
        gAskedHeight = h;
        gSurfaceWidth = realW;
        gSurfaceHeight = realH;
    }
#ifdef __SWITCH2__
    // A swap interval would replace the frame rates with N/60 s presents.
    applyFrameLimit();
#else
    eglSwapInterval(gDisplay, 1);
#endif
    return true;
}

}  // namespace

bool init()
{
#ifdef __SWITCH2__
    // 1920 x 1080 in the hand; 0 x 0 docked follows the console's own output size (4K on a
    // 4K TV). Asking for the TV's size outright instead makes the compositor zoom the picture.
    noteTv();
    const Result modes = nwindowSetModeDimensions(nwindowGetDefault(), 1920, 1080, 0, 0);
    if (R_FAILED(modes)) {
        logPrintf("gpu: per-mode window sizes refused (0x%x)", unsigned(modes));
    }
#endif
    sizeForMode(&gWidth, &gHeight);

    gDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (gDisplay == EGL_NO_DISPLAY) {
        logPrintf("gpu: no EGL display (%d)", int(eglGetError()));
        return false;
    }
    eglInitialize(gDisplay, nullptr, nullptr);
    if (eglBindAPI(EGL_OPENGL_ES_API) == EGL_FALSE) {
        logPrintf("gpu: no OpenGL ES (%d)", int(eglGetError()));
        return false;
    }
    const EGLint configAttributes[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
                                       EGL_RED_SIZE,        8,
                                       EGL_GREEN_SIZE,      8,
                                       EGL_BLUE_SIZE,       8,
                                       EGL_ALPHA_SIZE,      8,
                                       EGL_DEPTH_SIZE,      24,
                                       EGL_STENCIL_SIZE,    0,
                                       EGL_NONE};
    EGLint configs = 0;
    eglChooseConfig(gDisplay, configAttributes, &gConfig, 1, &configs);
    if (configs == 0) {
        logPrintf("gpu: no EGL config (%d)", int(eglGetError()));
        return false;
    }
    const EGLint contextAttributes[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    gContext = eglCreateContext(gDisplay, gConfig, EGL_NO_CONTEXT, contextAttributes);
    if (gContext == EGL_NO_CONTEXT) {
        logPrintf("gpu: no context (%d)", int(eglGetError()));
        return false;
    }
    if (!openSurface(gWidth, gHeight)) {
        return false;
    }
    if (gSurfaceWidth > 0 && gSurfaceHeight > 0) {
        gWidth = gSurfaceWidth;
        gHeight = gSurfaceHeight;
    }
    logPrintf("gpu: %s / %s", reinterpret_cast<const char*>(glGetString(GL_RENDERER)),
              reinterpret_cast<const char*>(glGetString(GL_VERSION)));

    // OpenGL ES 3.2 has `glDrawElementsBaseVertex`; asked for by name so a driver
    // without it is a slower frame and not a link error.
    {
        int major = 0, minor = 0;
        const char* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
        if (version != nullptr && std::sscanf(version, "OpenGL ES %d.%d", &major, &minor) == 2
            && (major > 3 || (major == 3 && minor >= 2))) {
            gDrawElementsBaseVertex = reinterpret_cast<DrawElementsBaseVertexFn>(
                eglGetProcAddress("glDrawElementsBaseVertex"));
        }
        logPrintf("gpu: base-vertex draws %s", gDrawElementsBaseVertex != nullptr ? "on" : "off");
    }

    glGenVertexArrays(1, &gVao);
    glBindVertexArray(gVao);

    // Two triangles a quad: 0 1 2, 0 2 3.
    {
        std::vector<u32> indices(usize(kMaxQuads) * 6);
        for (u32 q = 0; q < kMaxQuads; ++q) {
            const u32 v = q * 4;
            u32* out = &indices[usize(q) * 6];
            out[0] = v;
            out[1] = v + 1;
            out[2] = v + 2;
            out[3] = v;
            out[4] = v + 2;
            out[5] = v + 3;
        }
        glGenBuffers(1, &gQuadIndices);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gQuadIndices);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(indices.size() * sizeof(u32)),
                     indices.data(), GL_STATIC_DRAW);
    }

    glGenSamplers(3, gSamplers);
    for (int i = 0; i < 3; ++i) {
        const bool linear = i == int(Sampler::Linear);
        const GLint wrap = i == int(Sampler::Repeat) ? GL_REPEAT : GL_CLAMP_TO_EDGE;
        glSamplerParameteri(gSamplers[i], GL_TEXTURE_MIN_FILTER, linear ? GL_LINEAR : GL_NEAREST);
        glSamplerParameteri(gSamplers[i], GL_TEXTURE_MAG_FILTER, linear ? GL_LINEAR : GL_NEAREST);
        glSamplerParameteri(gSamplers[i], GL_TEXTURE_WRAP_S, wrap);
        glSamplerParameteri(gSamplers[i], GL_TEXTURE_WRAP_T, wrap);
    }
    glEnable(GL_DEPTH_TEST);
    return true;
}

void shutdown()
{
    if (gDisplay == EGL_NO_DISPLAY) {
        return;
    }
    glDeleteSamplers(3, gSamplers);
    glDeleteBuffers(1, &gQuadIndices);
    glDeleteVertexArrays(1, &gVao);
    eglMakeCurrent(gDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(gDisplay, gContext);
    eglDestroySurface(gDisplay, gSurface);
    eglTerminate(gDisplay);
    gDisplay = EGL_NO_DISPLAY;
}

bool docked()
{
    return appletGetOperationMode() == AppletOperationMode_Console;
}

int width()
{
    return gWidth;
}

int height()
{
    return gHeight;
}

bool pollSize()
{
#ifdef __SWITCH2__
    // Docking changes which row's frame rate applies even when the window keeps its size
    // (handheld and a 1080p docked mode are both 1920 x 1080).
    if ((appletGetOperationMode() == AppletOperationMode_Console) != gDocked) {
        applyFrameLimit();
    }
#endif
    int w = 0, h = 0;
    sizeForMode(&w, &h);
    if ((w == gAskedWidth && h == gAskedHeight) || w == gRefusedWidth) {
        return false;
    }
    // **The buffers are rebuilt, not resized.** libnx refuses new dimensions while
    // a surface's buffers are registered with the window, so the old surface has
    // to go first, and it is only freed once it is no longer current. The context
    // stays alive through this, and with it every texture, buffer and program.
    eglMakeCurrent(gDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroySurface(gDisplay, gSurface);
    gSurface = EGL_NO_SURFACE;
    if (!openSurface(w, h)) {
        // No memory for the bigger buffers: a picture of the wrong size keeps the
        // world alive where no surface at all would not.
        gRefusedWidth = w;
        openSurface(gAskedWidth, gAskedHeight);
        return false;
    }
    gWidth = gSurfaceWidth > 0 ? gSurfaceWidth : w;
    gHeight = gSurfaceHeight > 0 ? gSurfaceHeight : h;
    return true;
}

namespace {

int clampFps(int fps)
{
    return fps >= 120 ? 120 : (fps >= 90 ? 90 : (fps == 30 ? 30 : 60));
}

}  // namespace

void setFrameSettings(int dockedFps, int dockedRenderHeight, int handheldFps)
{
    gDockedFps = clampFps(dockedFps);
    gHandheldFps = clampFps(handheldFps);
    gDockedRenderHeight = dockedRenderHeight;
#ifdef __SWITCH2__
    if (gSurface != EGL_NO_SURFACE) {
        applyFrameLimit();
    }
#endif
}

void swap()
{
    eglSwapBuffers(gDisplay, gSurface);
}

void bindWindow()
{
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    viewport(0, 0, gWidth, gHeight);
    static bool logged = false;
    if (!logged) {
        logged = true;
        GLint vp[4] = {};
        glGetIntegerv(GL_VIEWPORT, vp);
        logPrintf("gpu: viewport set %dx%d, GL has %d,%d %dx%d", gWidth, gHeight, int(vp[0]),
                  int(vp[1]), int(vp[2]), int(vp[3]));
    }
}

void clear(float r, float g, float b, float a)
{
    glDisable(GL_SCISSOR_TEST);
    clearScissored(r, g, b, a);
}

void clearScissored(float r, float g, float b, float a)
{
    glDepthMask(GL_TRUE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(r, g, b, a);
    glClearDepthf(1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void viewport(int x, int y, int w, int h)
{
    glViewport(x, y, w, h);
}

void scissor(int x, int y, int w, int h, int targetHeight)
{
    glEnable(GL_SCISSOR_TEST);
    glScissor(x, targetHeight - (y + h), w, h);
}

void scissorOff()
{
    glDisable(GL_SCISSOR_TEST);
}

void clearDepth()
{
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    glClearDepthf(1.0f);
    glClear(GL_DEPTH_BUFFER_BIT);
}

void depthRange(float nearValue, float farValue)
{
    glDepthRangef(nearValue, farValue);
}

void polygonOffset(float factor, float units)
{
    if (factor == 0.0f && units == 0.0f) {
        glDisable(GL_POLYGON_OFFSET_FILL);
        return;
    }
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(factor, units);
}

void depth(bool test, bool write, Compare compare)
{
    if (test) {
        glEnable(GL_DEPTH_TEST);
    } else {
        glDisable(GL_DEPTH_TEST);
    }
    glDepthMask(write ? GL_TRUE : GL_FALSE);
    switch (compare) {
    case Compare::Always:
        glDepthFunc(GL_ALWAYS);
        break;
    case Compare::Less:
        glDepthFunc(GL_LESS);
        break;
    case Compare::LessEqual:
        glDepthFunc(GL_LEQUAL);
        break;
    }
}

void cull(bool cullBack)
{
    glFrontFace(GL_CCW);
    glCullFace(GL_BACK);
    if (cullBack) {
        glEnable(GL_CULL_FACE);
    } else {
        glDisable(GL_CULL_FACE);
    }
}

void blendOff()
{
    glDisable(GL_BLEND);
}

void colourMask(bool on)
{
    const GLboolean flag = on ? GL_TRUE : GL_FALSE;
    glColorMask(flag, flag, flag, flag);
}

void blend(GLenum srcRgb, GLenum dstRgb, GLenum srcAlpha, GLenum dstAlpha)
{
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFuncSeparate(srcRgb, dstRgb, srcAlpha, dstAlpha);
}

void blendConstant(float alpha)
{
    glBlendColor(0.0f, 0.0f, 0.0f, alpha);
    blend(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
}

void lineWidth(float pixels)
{
    glLineWidth(pixels);
}

void use(const Program& program)
{
    glUseProgram(program.id);
}

void bindTexture(int unit, GLuint texture, Sampler sampler)
{
    glActiveTexture(GL_TEXTURE0 + GLenum(unit));
    glBindTexture(GL_TEXTURE_2D, texture);
    glBindSampler(GLuint(unit), gSamplers[int(sampler)]);
}

void draw(GLuint buffer, VertexLayout layout, Primitive primitive, u32 first, u32 count,
          usize byteOffset)
{
    if (buffer == 0 || count == 0) {
        return;
    }
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    const usize stride = strideOf(layout);
    const GLvoid* base = reinterpret_cast<const GLvoid*>(byteOffset + usize(first) * stride);
    auto at = [&](usize offset) {
        return reinterpret_cast<const GLvoid*>(reinterpret_cast<usize>(base) + offset);
    };
    switch (layout) {
    case VertexLayout::World:
        glEnableVertexAttribArray(0);
        glEnableVertexAttribArray(1);
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(0, 2, GL_SHORT, GL_FALSE, GLsizei(stride), at(0));
        glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_FALSE, GLsizei(stride), at(4));
        glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_FALSE, GLsizei(stride), at(8));
        break;
    case VertexLayout::Detail:
        glEnableVertexAttribArray(0);
        glEnableVertexAttribArray(1);
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(0, 4, GL_SHORT, GL_FALSE, GLsizei(stride), at(0));
        glVertexAttribPointer(1, 2, GL_SHORT, GL_FALSE, GLsizei(stride), at(8));
        glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_FALSE, GLsizei(stride), at(12));
        break;
    case VertexLayout::Line:
        glEnableVertexAttribArray(0);
        glDisableVertexAttribArray(1);
        glDisableVertexAttribArray(2);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, GLsizei(stride), at(0));
        break;
    }
    switch (primitive) {
    case Primitive::Quads: {
        u32 quads = count / 4;
        if (quads > kMaxQuads) {
            quads = kMaxQuads;
        }
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gQuadIndices);
        glDrawElements(GL_TRIANGLES, GLsizei(quads * 6), GL_UNSIGNED_INT, nullptr);
        break;
    }
    case Primitive::Triangles:
        glDrawArrays(GL_TRIANGLES, 0, GLsizei(count));
        break;
    case Primitive::Lines:
        glDrawArrays(GL_LINES, 0, GLsizei(count));
        break;
    }
}

bool canBaseVertex()
{
    return gDrawElementsBaseVertex != nullptr;
}

namespace {

// Points the attributes of `layout` at the start of the bound array buffer.
void pointAttributes(VertexLayout layout, usize base)
{
    const usize stride = strideOf(layout);
    auto at = [&](usize offset) { return reinterpret_cast<const GLvoid*>(base + offset); };
    switch (layout) {
    case VertexLayout::World:
        glEnableVertexAttribArray(0);
        glEnableVertexAttribArray(1);
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(0, 2, GL_SHORT, GL_FALSE, GLsizei(stride), at(0));
        glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_FALSE, GLsizei(stride), at(4));
        glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_FALSE, GLsizei(stride), at(8));
        break;
    case VertexLayout::Detail:
        glEnableVertexAttribArray(0);
        glEnableVertexAttribArray(1);
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(0, 4, GL_SHORT, GL_FALSE, GLsizei(stride), at(0));
        glVertexAttribPointer(1, 2, GL_SHORT, GL_FALSE, GLsizei(stride), at(8));
        glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_FALSE, GLsizei(stride), at(12));
        break;
    case VertexLayout::Line:
        glEnableVertexAttribArray(0);
        glDisableVertexAttribArray(1);
        glDisableVertexAttribArray(2);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, GLsizei(stride), at(0));
        break;
    }
}

}  // namespace

void bindVertices(GLuint buffer, VertexLayout layout)
{
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    pointAttributes(layout, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gQuadIndices);
}

void drawQuadsFrom(u32 baseVertex, u32 count)
{
    u32 quads = count / 4;
    if (quads > kMaxQuads) {
        quads = kMaxQuads;
    }
    if (quads == 0) {
        return;
    }
    gDrawElementsBaseVertex(GL_TRIANGLES, GLsizei(quads * 6), GL_UNSIGNED_INT, nullptr,
                            GLint(baseVertex));
}

void uniform4(GLint location, const float* values, int vec4s)
{
    if (location >= 0) {
        glUniform4fv(location, vec4s, values);
    }
}

void uniform1(GLint location, float value)
{
    if (location >= 0) {
        glUniform1f(location, value);
    }
}

}  // namespace gfx
}  // namespace mc::nx
