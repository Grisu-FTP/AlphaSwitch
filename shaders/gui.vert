#version 300 es
precision highp float;
precision highp int;
// The HUD: mesh::DetailVertex in screen space, as core/render/hud_mesh writes
// it -- position in sixteenths of a scaled-GUI pixel, top-left origin -- and
// the same layout for the hotbar, crosshair and counts platform/switch/hud adds.
// The light byte is the quad's alpha here; hud_mesh writes 0xFF.
layout(location = 0) in vec4 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aColour;

// xy: clip-space size of one GUI sub-pixel (scale device pixels over the
// panel, in sixteenths). zw: where the list's top-left GUI pixel is in clip
// space -- (-1, 1) for a list that fills its panel, and inside that for one
// opened with a television border. See GuiDraw::open.
uniform vec4 uScreen;

out vec2 vUv;
out vec4 vColour;

void main()
{
    gl_Position = vec4(aPos.x * uScreen.x + uScreen.z, uScreen.w - aPos.y * uScreen.y, 0.0, 1.0);
    vUv = aUv * (1.0 / 16384.0);
    vColour = aColour * (1.0 / 255.0);
}
