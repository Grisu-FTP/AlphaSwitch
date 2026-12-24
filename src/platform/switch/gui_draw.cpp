// See gui_draw.hpp.

#include "platform/switch/gui_draw.hpp"

#include "platform/switch/log.hpp"
#include "platform/switch/shader_sources.hpp"

namespace mc::nx {

namespace {

// A full menu with its tiled background is a few hundred quads; text is a quad a glyph.
// Twice that for a split screen.
constexpr int kMaxVertices = 40960;

}  // namespace

GuiRenderer::GuiRenderer() : GuiDraw(&makeTexture, kMaxVertices) {}

bool GuiRenderer::init()
{
    shutdown();
    if (!buildProgram(&program_, shaders::kGuiVert, shaders::kGuiFrag, "gui")) {
        logPrintf("gui: shader did not load");
        return false;
    }
    loaded_ = true;
    uScreen_ = uniformOf(program_, "uScreen");

    return makeSheets() && store_.create(sizeof(mesh::DetailVertex) * kMaxVertices)
           && uScreen_ >= 0;
}

void GuiRenderer::shutdown()
{
    if (loaded_) {
        destroyProgram(&program_);
        loaded_ = false;
    }
    dropSheets();
    store_.destroy();
}

mesh::DetailVertex* GuiRenderer::frameVertices(int parity)
{
    return static_cast<mesh::DetailVertex*>(store_.data(parity));
}

void GuiRenderer::sendVertices(int parity, int count)
{
    store_.upload(parity, sizeof(mesh::DetailVertex) * usize(count));
}

void GuiRenderer::draw(const List& list)
{
    if (!loaded_ || vertices() == nullptr || list.batches.empty()) {
        return;
    }
    gfx::use(program_);
    float screen[4];
    clipTransform(list, screen);
    gfx::uniform4(uScreen_, screen, 1);
    gfx::depth(false, false, gfx::Compare::Always);
    gfx::cull(false);
    for (const List::Batch& batch : list.batches) {
        if (batch.texture == nullptr || !batch.texture->valid()) {
            continue;
        }
        if (batch.blend == Blend::Invert) {
            gfx::blend(GL_ONE_MINUS_DST_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_ZERO, GL_ONE);
        } else if (batch.blend == Blend::Vignette) {
            gfx::blend(GL_ZERO, GL_ONE_MINUS_SRC_COLOR, GL_ZERO, GL_ONE);
        } else {
            gfx::blend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
        }
        gfx::bindTexture(0, static_cast<const Texture*>(batch.texture)->id(),
                         Sampler::Nearest);
        gfx::draw(store_.buffer(parity()), VertexLayout::Detail, Primitive::Quads,
                  u32(batch.first), u32(batch.count));
    }
    gfx::blendOff();
}

}  // namespace mc::nx
