// The GUI for a gamepad. See gui_feed.hpp.

#include "platform/switch/gui_feed.hpp"

#include "core/play/split_screen.hpp"
#include "platform/switch/input.hpp"

#include "core/util/worker.hpp"
#include "platform/switch/log.hpp"

#include <condition_variable>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

namespace mc::nx {

namespace {

using net::pad::FrameBytes;

// The other console keeps 256 at most; a texture of a menu opened again is a new
// one each time.
constexpr usize kWornTextures = 160;

// A texture as it was when a frame that uses it was offered.
struct Snapshot {
    u16 id = 0;
    u16 serial = 0;
    net::UiImage image;
};

struct Job {
    net::UiFrame frames[GuiFeed::kPictures];
    bool fresh[GuiFeed::kPictures] = {};
    std::vector<Snapshot> textures;  // those that changed
};

struct PackedTexture {
    u16 id = 0;
    u16 serial = 0, from = 0;
    int width = 0, height = 0;
    FrameBytes whole, change;
};

bool sameFrame(const net::UiFrame& a, const net::UiFrame& b)
{
    if (a.kind != b.kind || a.width != b.width || a.height != b.height || a.scale != b.scale
        || a.originX != b.originX || a.originY != b.originY || a.deviceWidth != b.deviceWidth
        || a.deviceHeight != b.deviceHeight || a.dollBefore != b.dollBefore
        || a.panorama != b.panorama || a.preview.sheet != b.preview.sheet
        || a.preview.cursor != b.preview.cursor || a.preview.first != b.preview.first
        || a.preview.pages != b.preview.pages
        || a.textures.size() != b.textures.size() || a.batches.size() != b.batches.size()
        || a.vertices.size() != b.vertices.size()) {
        return false;
    }
    for (usize i = 0; i < a.textures.size(); ++i) {
        if (a.textures[i].id != b.textures[i].id
            || a.textures[i].serial != b.textures[i].serial) {
            return false;
        }
    }
    for (usize i = 0; i < a.batches.size(); ++i) {
        if (a.batches[i].texture != b.batches[i].texture
            || a.batches[i].blend != b.batches[i].blend
            || a.batches[i].quads != b.batches[i].quads) {
            return false;
        }
    }
    return a.vertices.empty()
           || std::memcmp(a.vertices.data(), b.vertices.data(),
                          a.vertices.size() * sizeof(a.vertices[0])) == 0;
}

}  // namespace

struct GuiFeed::Impl {
    // ---- the main thread's ----------------------------------------------------
    net::UiFrame building;
    net::UiFrame offered[kPictures];  // the last ones that went in
    std::map<u16, u16> taken;  // by texture id, the serial last copied
    void* thread = nullptr;

    // ---- under the mutex -------------------------------------------------------
    std::mutex mutex;
    std::condition_variable wake;
    bool quit = false;
    bool waiting = false;  // `next` holds something
    Job next;
    FrameBytes readyUi[kPictures];
    bool dropped[kPictures] = {};
    std::vector<PackedTexture> readyTextures;

    // ---- the worker's ----------------------------------------------------------
    Job job;
    std::map<u16, Snapshot> before;
    std::vector<u8> scratch;

    static void entry(void* arg) { static_cast<Impl*>(arg)->run(); }

    void run()
    {
        for (;;) {
            {
                std::unique_lock<std::mutex> lock(mutex);
                wake.wait(lock, [this] { return quit || waiting; });
                if (quit) {
                    return;
                }
                std::swap(job, next);
                next.textures.clear();
                for (bool& fresh : next.fresh) {
                    fresh = false;
                }
                waiting = false;
            }
            pack();
        }
    }

    void pack()
    {
        std::vector<PackedTexture> textures;
        for (Snapshot& shot : job.textures) {
            PackedTexture out;
            out.id = shot.id;
            out.serial = shot.serial;
            out.width = shot.image.width;
            out.height = shot.image.height;
            auto whole = std::make_shared<std::vector<u8>>();
            if (!net::packImage(shot.image, nullptr, &scratch, whole.get())) {
                continue;
            }
            out.whole = std::move(whole);
            const auto had = before.find(shot.id);
            if (had != before.end()) {
                auto change = std::make_shared<std::vector<u8>>();
                if (net::packImage(shot.image, &had->second.image, &scratch, change.get())) {
                    out.change = std::move(change);
                    out.from = had->second.serial;
                }
            }
            const u16 id = shot.id;
            before[id] = std::move(shot);
            textures.push_back(std::move(out));
        }
        job.textures.clear();
        FrameBytes packed[kPictures];
        for (int i = 0; i < kPictures; ++i) {
            auto ui = std::make_shared<std::vector<u8>>();
            if (job.fresh[i] && net::packUi(job.frames[i], &scratch, ui.get())) {
                packed[i] = std::move(ui);
            }
        }

        std::lock_guard<std::mutex> lock(mutex);
        for (PackedTexture& t : textures) {
            readyTextures.push_back(std::move(t));
        }
        for (int i = 0; i < kPictures; ++i) {
            if (packed[i] != nullptr) {
                readyUi[i] = std::move(packed[i]);
            }
        }
    }
};

GuiFeed::GuiFeed() : impl_(std::make_unique<Impl>())
{
    if (const WorkerSpawn spawn = workerSpawn()) {
        impl_->thread = spawn(&Impl::entry, impl_.get(), WorkerRole::Net);
    }
    if (impl_->thread == nullptr) {
        logPrintf("gui feed: no worker, so no GUI for the gamepads");
    }
}

GuiFeed::~GuiFeed()
{
    if (impl_->thread != nullptr) {
        {
            std::lock_guard<std::mutex> lock(impl_->mutex);
            impl_->quit = true;
        }
        impl_->wake.notify_one();
        workerJoin()(impl_->thread);
    }
}

bool GuiFeed::worn() const
{
    return impl_->taken.size() > kWornTextures;
}

void GuiFeed::offer(const GuiDraw& gui, const GuiPicture* pictures)
{
    for (int i = 0; i < kPictures; ++i) {
        if (pictures[i].count > 0) {
            offer(gui, i, pictures[i]);
        } else if (!impl_->offered[i].batches.empty()) {
            impl_->offered[i].clear();
            std::lock_guard<std::mutex> lock(impl_->mutex);
            impl_->next.fresh[i] = false;
            impl_->readyUi[i].reset();
            impl_->dropped[i] = true;
        }
    }
}

void GuiFeed::offer(const GuiDraw& gui, int at, const GuiPicture& picture)
{
    Impl& it = *impl_;
    const GuiDraw::List* const* lists = picture.lists;
    const int count = picture.count;
    const mesh::DetailVertex* vertices = gui.vertices();
    if (it.thread == nullptr || vertices == nullptr) {
        return;
    }
    net::UiFrame& out = it.building;
    out.clear();
    out.kind = picture.kind;
    out.panorama = picture.panorama;
    const GuiDraw::List& first = *lists[0];
    out.width = i16(first.width);
    out.height = i16(first.height);
    out.scale = i16(first.scale);
    out.originX = i16(first.originX);
    out.originY = i16(first.originY);
    out.deviceWidth = i16(first.deviceWidth);
    out.deviceHeight = i16(first.deviceHeight);
    const Texture* used[net::kMaxUiTextures] = {};
    for (int l = 0; l < count; ++l) {
        for (const GuiDraw::List::Batch& batch : lists[l]->batches) {
            const auto* texture = static_cast<const Texture*>(batch.texture);
            if (texture == nullptr || !texture->valid() || batch.count < 4) {
                continue;
            }
            usize sheet = 0;
            while (sheet < out.textures.size() && used[sheet] != texture) {
                ++sheet;
            }
            if (sheet == out.textures.size()) {
                if (sheet == usize(net::kMaxUiTextures)) {
                    continue;
                }
                used[sheet] = texture;
                out.textures.push_back(
                    {u16(texture->serial()), u16(texture->version())});
            }
            if (out.batches.size() == usize(net::kMaxUiBatches)) {
                break;
            }
            out.batches.push_back({u8(sheet), u8(batch.blend), u16(batch.count / 4)});
            out.vertices.insert(out.vertices.end(), vertices + batch.first,
                                vertices + batch.first + batch.count / 4 * 4);
        }
        if (l == 0 && count > 1) {
            out.dollBefore = u16(out.batches.size());
        }
    }
    if ((picture.kind == net::UiKind::Skins || picture.kind == net::UiKind::Packs)
        && picture.preview != nullptr) {
        // **Listed though no quad is cut from it**, so it is sent and the frame
        // waits for it as for any other.
        out.preview.cursor = picture.preview->cursor;
        out.preview.first = picture.preview->first;
        out.preview.pages = picture.preview->pages;
        const Texture* sheet = picture.sheet;
        if (sheet != nullptr && sheet->valid()) {
            usize at = 0;
            while (at < out.textures.size() && used[at] != sheet) {
                ++at;
            }
            if (at == out.textures.size() && at < usize(net::kMaxUiTextures)) {
                used[at] = sheet;
                out.textures.push_back({u16(sheet->serial()), u16(sheet->version())});
            }
            if (at < out.textures.size()) {
                out.preview.sheet = u8(at);
            }
        }
    }
    if (sameFrame(out, it.offered[at])) {
        return;
    }
    std::swap(it.offered[at], it.building);
    const net::UiFrame& offered = it.offered[at];
    {
        std::lock_guard<std::mutex> lock(it.mutex);
        it.next.frames[at] = offered;
        it.next.fresh[at] = true;
        it.dropped[at] = false;
        for (usize i = 0; i < offered.textures.size(); ++i) {
            const net::UiTexture& wanted = offered.textures[i];
            const auto had = it.taken.find(wanted.id);
            if (had != it.taken.end() && had->second == wanted.serial) {
                continue;
            }
            it.taken[wanted.id] = wanted.serial;
            // A copy that still waits gives way to this one.
            Snapshot* shot = nullptr;
            for (Snapshot& s : it.next.textures) {
                shot = s.id == wanted.id ? &s : shot;
            }
            if (shot == nullptr) {
                it.next.textures.emplace_back();
                shot = &it.next.textures.back();
            }
            shot->id = wanted.id;
            shot->serial = wanted.serial;
            shot->image.width = used[i]->width();
            shot->image.height = used[i]->height();
            shot->image.rgba.assign(used[i]->pixels(),
                                    used[i]->pixels()
                                        + usize(used[i]->width()) * usize(used[i]->height()) * 4);
        }
        it.waiting = true;
    }
    it.wake.notify_one();
}

void GuiFeed::deliver(net::pad::ScreenHost& screens, u32 nowMs)
{
    std::vector<PackedTexture> textures;
    FrameBytes ui[kPictures];
    bool dropped[kPictures] = {};
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        textures.swap(impl_->readyTextures);
        for (int i = 0; i < kPictures; ++i) {
            ui[i].swap(impl_->readyUi[i]);
            dropped[i] = impl_->dropped[i];
        }
    }
    for (PackedTexture& t : textures) {
        screens.setTexture(t.id, t.serial, t.width, t.height, std::move(t.whole), t.from,
                           std::move(t.change));
    }
    for (int i = 0; i < kPictures; ++i) {
        // What was still being packed when it was dropped is dropped here.
        if (ui[i] != nullptr || dropped[i]) {
            screens.setUi(i, dropped[i] ? nullptr : std::move(ui[i]), nowMs);
        }
    }
}

void openReceived(GuiDraw& gui, const net::UiFrame& frame,
                  const Texture* (*texture)(void* ctx, u16 id), void* ctx,
                  GuiDraw::List* under, GuiDraw::List* over)
{
    for (GuiDraw::List* list : {under, over}) {
        list->batches.clear();
        // **Its own panel, not this one's**: the lists are drawn over the whole
        // window whatever size they were laid out for.
        list->width = frame.width;
        list->height = frame.height;
        list->scale = frame.scale > 0 ? frame.scale : 1;
        list->originX = frame.originX;
        list->originY = frame.originY;
        list->deviceWidth = frame.deviceWidth > 0 ? frame.deviceWidth : 1;
        list->deviceHeight = frame.deviceHeight > 0 ? frame.deviceHeight : 1;
        // **A part of a split television, in the middle of this one**: it is wider or
        // narrower than a screen, and stretched to one its letters would be too.
        if (frame.deviceWidth > 1 && frame.deviceHeight > 1) {
            const play::Pane box = play::boxAround(frame.deviceWidth, frame.deviceHeight,
                                                   kTouchWidth, kTouchHeight);
            list->originX += box.x;
            list->originY += box.y;
            list->deviceWidth = box.width;
            list->deviceHeight = box.height;
        }
    }
    usize at = 0;
    for (usize i = 0; i < frame.batches.size(); ++i) {
        const net::UiBatch& batch = frame.batches[i];
        const usize count = usize(batch.quads) * 4;
        if (batch.texture < frame.textures.size() && batch.blend <= u8(GuiDraw::Blend::Vignette)) {
            const Texture* sheet = texture(ctx, frame.textures[batch.texture].id);
            if (sheet != nullptr) {
                gui.rawInset(i < frame.dollBefore ? under : over, sheet,
                             GuiDraw::Blend(batch.blend), frame.vertices.data() + at, int(count));
            }
        }
        at += count;
    }
}

}  // namespace mc::nx
