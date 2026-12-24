// See menu_preview.hpp.

#include "platform/switch/menu_preview.hpp"

#include "core/texture/entity_skins.hpp"
#include "core/world/daylight.hpp"

#include "platform/switch/log.hpp"
#include "platform/switch/shader_sources.hpp"

#include <algorithm>
#include <cstring>

namespace mc::nx {

namespace {

// How many 1.8 MB diorama grids the worker keeps. The 3DS measures this against its
// remaining heap every time; a console with a gigabyte does not have to.
constexpr usize kGridLimit = 12;

// a1.1.2's glAlphaFunc(GL_GREATER, 0.1): leaves and glass are cut-outs here as
// they are in the world.
constexpr float kAlphaRef = 0.1f;

// The memory every preview vertex buffer lives in: a block the CPU writes, with a GL
// buffer behind it.
GlBlockAllocator gBuffers;

// A terrain atlas into a texture made for it on first use.
bool storeSheet(Texture* texture, const u8* rgba)
{
    if (!texture->valid() && !texture->create(texture::kAtlasEdge, texture::kAtlasEdge)) {
        return false;
    }
    texture->upload(rgba);
    return true;
}

}  // namespace

bool MenuPreview::init()
{
    shutdown();

    if (!buildProgram(&program_, shaders::kDetailVert, shaders::kDetailFrag, "preview")) {
        logPrintf("preview: detail shader did not load");
        return false;
    }
    // Set before the next failure can happen, so `shutdown` frees the
    // program whatever goes wrong under it.
    loaded_ = true;

    uViewProj_ = uniformOf(program_, "uViewProj");
    uOrigin_ = uniformOf(program_, "uOrigin");
    uFog_ = uniformOf(program_, "uFog");
    uFogColour_ = uniformOf(program_, "uFogColour");
    uAlphaRef_ = uniformOf(program_, "uAlphaRef");
    sAtlas_ = 0;
    sLightmap_ = 1;
    if (uViewProj_ < 0 || uOrigin_ < 0) {
        logPrintf("preview: detail shader has no view-projection uniform");
        shutdown();
        return false;
    }

    // One white texel, which is what the diorama's coloured stream samples: its
    // colour is in the vertex.
    // The skin sheet is 4 x 8 pages of 64 x 32, which is 256 x 256 -- the same
    // shape the entity sheet has, for the same reason.
    if (!white_.create(8, 8) || !lightmap_.create(16, 16)
        || !skinSheet_.create(4 * texture::kSkinPageWidth, 8 * texture::kSkinPageHeight)) {
        logPrintf("preview: out of memory for the sheets");
        shutdown();
        return false;
    }
    for (int y = 0; y < 8; ++y) {
        std::memset(white_.row(y), 0xFF, 8 * 4);
    }
    white_.flush();

    // **Noon, written once.** The diorama is never at night and the skins and
    // the pack scene are drawn at full brightness, so nothing here ever moves
    // the lightmap the way `Renderer::setWorldTime` does.
    for (int sky = 0; sky < 16; ++sky) {
        u8* row = lightmap_.row(sky);
        for (int block = 0; block < 16; ++block) {
            const int level = world::effectiveLightLevel(sky, block, 0);
            const u8 v = u8(world::lightBrightness(level) * 255.0f + 0.5f);
            row[block * 4 + 0] = v;
            row[block * 4 + 1] = v;
            row[block * 4 + 2] = v;
            row[block * 4 + 3] = 255;
        }
    }
    lightmap_.flush();

    Config config;
    config.gridLimit = [](usize) { return kGridLimit; };
    if (!begin(config)) {
        logPrintf("preview: out of memory for the scenes");
        shutdown();
        return false;
    }
    return true;
}

void MenuPreview::shutdown()
{
    end();
    for (Texture& pack : packs_) {
        pack.destroy();
    }
    atlas_.destroy();
    skinSheet_.destroy();
    lightmap_.destroy();
    white_.destroy();
    if (loaded_) {
        destroyProgram(&program_);
        loaded_ = false;
    }
}

void* MenuPreview::allocVertices(usize bytes)
{
    return gBuffers.allocate(bytes, render::VboTier::Linear);
}

void MenuPreview::freeVertices(void* block)
{
    gBuffers.release(block, 0, render::VboTier::Linear);
}

void MenuPreview::flushVertices(void* block, usize offset, usize bytes)
{
    flushPooled(block, offset, bytes);
}

bool MenuPreview::storeSkinPage(int page, const u8* rgba)
{
    const int px = (page % 4) * texture::kSkinPageWidth;
    const int py = (page / 4) * texture::kSkinPageHeight;
    const usize rowBytes = usize(texture::kSkinPageWidth) * 4;
    for (int y = 0; y < texture::kSkinPageHeight; ++y) {
        std::memcpy(skinSheet_.row(py + y) + usize(px) * 4, rgba + usize(y) * rowBytes, rowBytes);
    }
    skinSheet_.flushRows(py, texture::kSkinPageHeight);
    return true;
}

bool MenuPreview::storePack(int index, const u8* rgba)
{
    return storeSheet(&packs_[index], rgba);
}

bool MenuPreview::storeAtlas(const u8* rgba)
{
    return storeSheet(&atlas_, rgba);
}

void MenuPreview::bindPipeline(const PreviewView& view)
{
    view_ = view;
    // **The depth buffer is this pass's alone.** The backdrop behind it is GUI
    // quads, which write no depth, and the labels in front of it are the same --
    // so a clear here is the whole of the depth this screen ever uses, and the
    // menu that was drawn before it keeps its colour.
    gfx::bindWindow();
    if (view.wholeHeight > 0) {
        // Left like this: what is drawn over the figure belongs to the same part.
        gfx::viewport(view.windowX, view.wholeHeight - view.windowY - view.windowHeight,
                      view.windowWidth, view.windowHeight);
    }
    gfx::depthRange(0.0f, 1.0f);
    gfx::clearDepth();

    gfx::use(program_);
    gfx::depth(true, true, gfx::Compare::LessEqual);
    // Both faces, as the world's own detail pass draws them: a crossed square is
    // one quad seen from either side.
    gfx::cull(false);
    // Nothing here is translucent -- the cut-outs are the alpha test's -- so the
    // blender is off and the fog is flat.
    gfx::blendOff();
    gfx::uniform1(uAlphaRef_, kAlphaRef);

    if (uFog_ >= 0) {
        const float none[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        gfx::uniform4(uFog_, none, 1);
    }
    if (uFogColour_ >= 0) {
        const float black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        gfx::uniform4(uFogColour_, black, 1);
    }
    if (sLightmap_ >= 0 && lightmap_.valid()) {
        gfx::bindTexture(sLightmap_, lightmap_.id(), Sampler::Nearest);
    }
}

void MenuPreview::setView(const preview::PreviewCamera& camera)
{
    // Through the list's own scale and corner -- the transform `GuiDraw::draw` uses, so the
    // picture lands where the labels think it does even with a television border under it.
    const Mat4 mvp = preview::previewProjection(view_, camera);
    gfx::uniform4(uViewProj_, &mvp.m[0][0], 4);

    // **The mesh's own units.** `shaders/detail.vert` multiplies a position by
    // `uOrigin.w / 1024`, so a diorama written in 64ths of a block asks for 16 and
    // everything in the detail format's own 1024ths asks for 1.
    const float origin[4] = {0.0f, 0.0f, 0.0f, 1024.0f / camera.unitsPerBlock};
    gfx::uniform4(uOrigin_, origin, 1);
}

const Texture& MenuPreview::textureOf(preview::PreviewSheet sheet) const
{
    switch (sheet.which) {
    case preview::PreviewSheet::Atlas:
        return atlas_;
    case preview::PreviewSheet::Skins:
        return skinSheet_;
    case preview::PreviewSheet::Pack:
        return packs_[sheet.pack];
    case preview::PreviewSheet::Given:
        return given_ != nullptr ? *given_ : white_;
    case preview::PreviewSheet::White:
        break;
    }
    return white_;
}

void MenuPreview::drawVertices(const void* block, u32 first, u32 count,
                               preview::PreviewSheet sheet)
{
    const Texture& texture = textureOf(sheet);
    if (block == nullptr || count < 4 || !texture.valid()) {
        return;
    }
    if (sAtlas_ >= 0) {
        gfx::bindTexture(sAtlas_, texture.id(), Sampler::Nearest);
    }
    // **The whole buffer, with the span as a first vertex**, as
    // `Renderer::drawSpan` does.
    gfx::draw(bufferOf(block), VertexLayout::Detail, Primitive::Quads, first, count);
}

void MenuPreview::draw(const PreviewView& view)
{
    if (!ready() || screen() == PreviewScreen::None || view.deviceWidth <= 0
        || view.deviceHeight <= 0) {
        return;
    }
    bindPipeline(view);
    drawScreen(view.width, view.height);
}

const Texture* MenuPreview::describe(net::UiPreview* out)
{
    preview::PreviewSheet sheet;
    return describeScreen(out, &sheet) ? &textureOf(sheet) : nullptr;
}

void MenuPreview::drawRemote(const PreviewView& view, const Texture* sheet,
                             const net::UiPreview& what)
{
    if (!ready() || sheet == nullptr || !sheet->valid() || view.deviceWidth <= 0
        || view.deviceHeight <= 0) {
        return;
    }
    // A sheet of another size is not one of skins.
    if (screen() == PreviewScreen::Skins
        && (sheet->width() != skinSheet_.width() || sheet->height() != skinSheet_.height())) {
        return;
    }
    given_ = sheet;
    bindPipeline(view);
    drawRemoteScreen(view.width, view.height, what);
    given_ = nullptr;
}

void MenuPreview::drawPlayer(const PreviewView& view, const Texture& sheet,
                             const Texture& armourSheet, int pageX, int pageY, float footX,
                             float footY, float pixelsPerBlock, int clipX, int clipY, int clipW,
                             int clipH, const PlayerPose& pose)
{
    Figure figure;
    if (!sheet.valid() || view.deviceWidth <= 0 || view.deviceHeight <= 0
        || !buildFigure(pose, pageX, pageY, armourSheet.valid(), footX, footY, pixelsPerBlock,
                        &figure)) {
        return;
    }
    bindPipeline(view);
    // The rectangle in device pixels, held inside the screen.
    const int sx = std::max(0, view.originX + clipX * view.scale);
    const int sy = std::max(0, view.originY + clipY * view.scale);
    const int ex = std::min(view.deviceWidth, view.originX + (clipX + clipW) * view.scale);
    const int ey = std::min(view.deviceHeight, view.originY + (clipY + clipH) * view.scale);
    if (ex <= sx || ey <= sy) {
        return;
    }
    const int ww = view.windowWidth > 0 ? view.windowWidth : view.deviceWidth;
    const int wh = view.windowHeight > 0 ? view.windowHeight : view.deviceHeight;
    const int left = sx * ww / view.deviceWidth, top = sy * wh / view.deviceHeight;
    gfx::scissor(view.windowX + left, view.windowY + top, ex * ww / view.deviceWidth - left,
                 ey * wh / view.deviceHeight - top,
                 view.wholeHeight > 0 ? view.wholeHeight : wh);
    setView(figure.camera);
    given_ = &sheet;
    drawVertices(figure.block, figure.first, figure.count, {preview::PreviewSheet::Given});
    // Worn armour follows the body in the same block, out of the armour sheet.
    given_ = &armourSheet;
    drawVertices(figure.block, figure.first + figure.count, figure.armourCount,
                 {preview::PreviewSheet::Given});
    given_ = nullptr;
    // Whoever draws next on this screen expects the whole of it.
    gfx::scissorOff();
}

}  // namespace mc::nx
