#pragma once

// core/gui/gui_draw.hpp on OpenGL ES: the shader, the vertices' buffers and the draws.

#include "core/gui/gui_draw.hpp"
#include "platform/switch/gpu.hpp"

namespace mc::nx {

using gui::GuiDraw;

class GuiRenderer final : public GuiDraw {
public:
    GuiRenderer();
    ~GuiRenderer() override { shutdown(); }

    bool init();
    void shutdown();
    void draw(const List& list) override;

private:
    mesh::DetailVertex* frameVertices(int parity) override;
    void sendVertices(int parity, int count) override;

    Program program_;
    bool loaded_ = false;
    GLint uScreen_ = -1;
    VertexStore store_;
};

}  // namespace mc::nx
