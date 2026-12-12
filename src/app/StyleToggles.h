// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - the display style toggles of the Styles toolbar (and the Styles
// panel): X-ray, Back Edges, Wireframe, Colors, Shadows, Textures, Shaders.
// Each one goes on and off on its own: shadows without textures, textures
// without shadows, shadows and textures without the shaders...
#pragma once

#include "core/Document.h"

#include <array>

namespace forma::StyleToggles {

enum Toggle { XRay, BackEdges, Wireframe, Colors, Shadows, Textures, Shaders, Count };

struct Info {
    const char* key;  // the action's name (shortcuts, menus)
    const char* icon;
    const char* text;
    const char* tip;
};

inline const std::array<Info, Count>& all() {
    static const std::array<Info, Count> a = {{
        {"xray", "style_xray", "&X-ray", "X-ray: faces see-through, so what is behind them shows and can be picked"},
        {"backedges", "style_backedges", "&Back Edges", "Back Edges: the edges behind the faces, dashed"},
        {"wireframe", "style_wireframe", "&Wireframe", "Wireframe: edges only, no faces"},
        {"colors", "style_colors", "&Colors", "Colors: faces in their materials' colours (off: white fronts and the back face colour)"},
        {"shadows", "style_shadows", "&Shadows", "Shadows: the sun casts shadows on the faces and the ground"},
        {"textures", "style_textured", "&Textures", "Textures: the materials' images on the faces"},
        {"shaders", "style_shaders", "Sh&aders",
         "Shaders: surface shaders (PBR maps, waves, displacement and other deformation). Turning them on brings Colors and Textures back: they work on those."},
    }};
    return a;
}

inline bool isOn(const RenderStyle& s, int t) {
    switch (t) {
    case XRay: return s.xray;
    case BackEdges: return s.backEdges;
    case Wireframe: return s.faceStyle == RenderStyle::Wireframe;
    case Colors: return s.colors && s.faceStyle != RenderStyle::Monochrome;
    case Shadows: return s.shadows;
    case Textures: return s.textures || s.faceStyle == RenderStyle::ShadedTextures;
    case Shaders: return s.shaders;
    }
    return false;
}

inline void set(RenderStyle& s, int t, bool on) {
    s.normalizeFaceStyle();
    // What shows on faces brings the faces back (out of wireframe or hidden line).
    if (on && (t == Colors || t == Shadows || t == Textures || t == Shaders) &&
        (s.faceStyle == RenderStyle::Wireframe || s.faceStyle == RenderStyle::HiddenLine))
        s.faceStyle = RenderStyle::Shaded;
    switch (t) {
    case XRay: s.xray = on; break;
    case BackEdges: s.backEdges = on; break;
    case Wireframe:
        if (on) s.faceStyle = RenderStyle::Wireframe;
        else if (s.faceStyle == RenderStyle::Wireframe) s.faceStyle = RenderStyle::Shaded;
        break;
    case Colors: s.colors = on; break;
    case Shadows: s.shadows = on; break;
    case Textures: s.textures = on; break;
    case Shaders:
        s.shaders = on;
        if (on) s.colors = s.textures = true; // (what the shaders work on)
        break;
    }
}

} // namespace forma::StyleToggles
