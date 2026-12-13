// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - OpenGL 3.3 core renderer for the model viewport.
#pragma once

#include "Camera.h"
#include "RayScene.h"
#include "core/Document.h"
#include "render/Shading.h"

#include <QElapsedTimer>
#include <QOpenGLFunctions_3_3_Core>
#include <QString>

#include <array>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

class QOpenGLShaderProgram;

#include "core/Animus.h"

namespace animus {
struct HeightImage; // (core/SurfaceGen.h)
}

namespace forma {


enum class Dash { None = 0, Dashed = 1, Dotted = 2 };

// Transient drawing produced by the active tool (rubber bands, ghosts, ...).
struct Preview {
    struct Line {
        Vec3 a, b;
        Color color;
        float width = 1.0f;
        Dash dash = Dash::None;
        bool depthTest = false;
    };
    struct Poly {
        std::vector<Vec3> pts;
        Color color;
    };
    enum class MarkerKind { Endpoint, Midpoint, OnEdge, OnFace, Origin, Intersection, Guide, Center, Plain, Grip, GripHot };
    struct Marker {
        Vec3 p;
        MarkerKind kind = MarkerKind::Plain;
    };
    struct Label {
        Vec3 p;
        std::string text;
    };
    std::vector<Line> lines;
    std::vector<Poly> polys;
    std::vector<Marker> markers;
    std::vector<Label> labels; // drawn next to the cursor-ish world point
    std::set<Id> highlightFaces, highlightEdges;
    std::set<Id> highlightInstances;
    bool hideFaceSelection = false; // no selection pattern over the faces (it would hide their texture)
    // Faces/edges to hide while the tool shows a modified ghost (e.g. move).
    void clear() { *this = Preview(); }
    void line(const Vec3& a, const Vec3& b, const Color& c, float w = 1.0f, Dash d = Dash::None, bool depth = false) {
        lines.push_back({a, b, c, w, d, depth});
    }
    // a bone as Spatia's Creator Companion shows it: a see-through tetrahedron, its base round the head (the side laid
    // to its parent), its point at the tail; c's alpha its see-through-ness
    void bone(const Vec3& head, const Vec3& tail, const Color& c) {
        Vec3 dir = tail - head;
        const double len = dir.length();
        if (len < 1e-9) return;
        dir = dir / len;
        const Vec3 u = (std::fabs(dir.z) < 0.9 ? dir.cross(Vec3(0, 0, 1)) : dir.cross(Vec3(1, 0, 0))).normalized(), v = dir.cross(u);
        const double r = len * 0.14;
        const Vec3 base = head + dir * (len * 0.12);
        Vec3 k[3];
        for (int i = 0; i < 3; ++i) k[i] = base + (u * std::cos(i * 2.0943951) + v * std::sin(i * 2.0943951)) * r;
        for (int i = 0; i < 3; ++i) {
            polys.push_back({{head, k[i], k[(i + 1) % 3]}, c});
            polys.push_back({{k[i], k[(i + 1) % 3], tail}, c});
        }
    }
};

class Renderer : protected QOpenGLFunctions_3_3_Core {
public:
    Renderer();
    ~Renderer();
    bool initialize(QString* log = nullptr);
    void cleanup();
    // the bone whose weights the Bone Weight Paint style shows (kNone: none)
    void setHeatBone(Id b) { heatBone_ = b; }
    void render(const Document& doc, const Camera& cam, const Preview& preview, double dpr);

    // Forgets per-document GPU data, for rendering a different document next.
    void invalidate();
    // Compiles a custom surface shader; false and the compiler's message (line
    // numbers count from the top of the shader code) when it does not build.
    bool compileSurfaceShader(const std::string& source, QString* log = nullptr);

    // The last frame drew a custom shader that uses _Time: keep repainting.
    bool animated() const { return animated_; }

    // "Real" sun shadows (Game Mode): a sharp map around the camera with soft,
    // contact-hardening edges on top of the whole-model one. radius: meters
    // around the camera it covers.
    void setSoftShadows(bool on, double radius = 40.0) { softShadows_ = on; nearShadowRadius_ = radius; }
    bool softShadows() const { return softShadows_; }

    // Bake Materials (render/MaterialBake): triangles drawn flat onto a page, once for each of the pictures a baked
    // material keeps. Each vertex is the renderer's own (position, normal, uv front, uv back, colour front, colour
    // back, surface: 22 floats) and then its place on the page (2 floats, 0 .. 1).
    struct BakeBatch {
        Id material = kNone;   // the model's material (kNone: `fallback`)
        Material fallback;
        bool front = true;     // the side it is (which of its uv and colour count)
        bool blend = false;    // painted over what is drawn before it
        std::vector<float> verts;
    };
    static constexpr int kBakeStride = 24;
    // out[k]: RGBA, rows from the top, of 1 albedo (sRGB, alpha its cover), 2 normal (in the page's frame),
    // 3 roughness, metallic and occlusion, 4 emission (sRGB), 5 opacity (alpha 1 where anything was drawn)
    bool bakePage(const Document& doc, int size, const std::vector<BakeBatch>& batches, std::array<std::vector<uint8_t>, 5>& out,
                  int passes = 5);
    // A material's Height map on the CPU (its relief is made from it), decoded once per picture.
    const HeightImage* heightImage(const Document& doc, Id mat);

    static Color axisColor(int axis);
    static constexpr int kMaxLights = shading::kMaxLights;

private:
    struct Batch {
        int first = 0, count = 0;
        Id matFront = kNone, matBack = kNone;
        bool texFront = false, texBack = false;
        bool transparent = false;
        bool paint = false; // Texture Brush layer, blended over the faces below
        bool advFront = false, advBack = false; // that side uses the PBR renderer
        bool shell = false;    // a material's layers over its surface (grass): alpha tested, only with textures, no shadow
        bool oneSided = false; // drawn on its front only (layers, things strewn on a surface)
        bool bothSides = false; // drawn once, not culled (grass cards: seen from either side, lit as the ground)
        bool cutout = false;    // a cut-out material (baked grass and layers): no shadow, nothing in the depth passes
                                // (they draw whole triangles: a blade's card would shade as a solid square)
        // when it is drawn: 0 opaque faces, 1 things on surfaces, 2 grass cards, 3 surfaces' layers, 4 painted
        // layers, 5 transparent faces (each phase over every chunk before the next)
        int phase = 0;
        // Texture Brush paint (core/PaintMask.h): drawn from the chunk's mask vertices, its mask from this page
        bool mask = false, maskColour = false;   // (the colour painted over the materials: its page's colour)
        int maskPage = -1;
    };
    static constexpr int kPhases = 6;
    struct GpuTex {
        unsigned id = 0;
        uint64_t revision = 0;
    };

    // A big mesh is drawn in chunks, its faces grouped by where they are (a grid), so a local change (a brush
    // stroke's step: Mesh::LocalChange) builds again only the chunks it touched, and chunks out of view are skipped.
    struct MeshChunk {
        unsigned vao = 0, vbo = 0;
        unsigned maskVao = 0, maskVbo = 0;   // the painted layers over its faces' masks (kMaskStride a vertex)
        std::vector<Batch> batches;
        std::vector<Id> faces;
        Vec3 fmin, fmax; // its faces' corners, as built: a change outside them leaves it as it is
        bool fany = false;
        Vec3 bmin, bmax; // all it draws (its faces and what their surfaces make)
        bool bany = false;
    };
    // GPU copy of one mesh's triangulated faces (the top level or a component
    // definition, drawn once per instance).
    struct MeshGpu {
        uint64_t revision = 0, matRevision = 0, heatKey = 0;
        std::vector<MeshChunk> chunks;
        std::vector<int> faceChunk;                  // by face: its chunk (-1: none)
        std::unordered_map<uint64_t, int> cellChunk; // grid cell -> chunk
        double cell = 0;                             // the grid's cell size (0: one chunk)
        std::vector<std::vector<float>> faceTris; // per face: triangle positions (for overlays)
        Vec3 bmin, bmax; // bounding box of the mesh (its own coordinates)
        bool bany = false;
        // its faces' mask tiles on the GPU: pages of kMaskPageCells x kMaskPageCells cells, each a tile with a
        // texel round it from its neighbours (cover: the materials' channels, colour: the colour over them)
        struct MaskPage {
            unsigned cover = 0, color = 0;
        };
        struct MaskSlot {
            int cell = 0;          // (page = cell / cells a page)
            uint64_t key = 0;      // what it was sent for: its tile's and its neighbours' revisions
        };
        std::vector<MaskPage> maskPages;
        std::map<std::tuple<Id, int, int>, MaskSlot> maskSlots;   // (face, tile x, tile y)
        int maskCells = 0;
        // where a face's tiles on a page are (its index): from its first tile, a texel a tile of its box of them,
        // row by row (rg: the tile's cell on the page, a: there is one), in a texture kMaskIndexWidth wide
        struct MaskRegion {
            int base = 0, size = 0;
        };
        unsigned maskIndex = 0;
        int maskIndexRows = 0;                        // (the texture's, as sent)
        std::vector<uint8_t> maskIndexData;           // RGBA
        std::map<Id, std::vector<MaskRegion>> maskRegions;   // by face
        std::vector<MaskRegion> maskFree;             // runs given back
        int maskIndexDirtyFrom = -1, maskIndexDirtyTo = -1;   // (rows to send again)
    };
    // The box (placed by xf) lies wholly outside the view: not drawn this
    // frame (it still casts shadows).
    bool outsideView(const MeshGpu& g, const Mat4& xf, const Mat4& viewProj) const;
    static bool outsideBox(const Vec3& mn, const Vec3& mx, const Mat4& mvp);
    // Edge lines collected for one frame.
    struct EdgeLists {
        std::vector<float> normal, profile, selected, hidden, faded, fadedProfile;
    };

    // changed: the box of the local changes since g was built (only the chunks it touches are built again); null:
    // all of it.
    void buildMesh(MeshGpu& g, const Mesh& m, const Document& doc, Id def = kNone, const std::pair<Vec3, Vec3>* changed = nullptr);
    // The cell a face's mask tile is drawn from (sent to the GPU again when it, or a neighbour, changed).
    int maskSlot(MeshGpu& g, Id f, const FaceMask& mask, const MaskTileKey& key);
    MeshGpu::MaskRegion maskRegion(MeshGpu& g, Id f, int size);
    void freeMaskRegions(MeshGpu& g, Id f);
    void sendMaskIndex(MeshGpu& g);
    void freeMaskPages(MeshGpu& g);
    unsigned curMaskTex_ = 0, curMaskIndex_ = 0;   // the batch being drawn's mask page and index (0: not a mask's)
    uint64_t heatKey(const Document& doc, Id def) const;   // (what the bone weight heat map of a mesh depends on; 0: not shown)
    Id heatBone_ = kNone;
    void freeMesh(MeshGpu& g);
    MeshGpu& meshGpu(const Document& doc, Id def); // kNone = top level
    void syncTextures(const Document& doc);
    void drawBackground(const Document& doc, const Camera& cam);
    // fade > 0 draws the mesh washed out and translucent (the rest of the model
    // while a component is open for editing).
    void drawMeshFaces(const MeshGpu& g, const Document& doc, const Camera& cam, const Mat4& model, float fade);
    void collectEdges(const Mesh& m, const Mat4& model, const Document& doc, const Camera& cam, const Preview& preview,
                      bool active, bool faded, EdgeLists& out, bool solid = false);
    void drawOverlayFaces(const std::vector<float>& tris, const Camera& cam, const Color& c, bool stipple);
    void drawLines(const std::vector<float>& data, const Camera& cam, float width, Dash dash, double dpr);
    void pushLine(std::vector<float>& d, const Vec3& a, const Vec3& b, const Color& c);
    std::map<Id, std::pair<uint64_t, std::shared_ptr<HeightImage>>> heights_;
    int bakeOut_ = 0;          // Bake Materials: which of the material's pictures is being drawn (0: none, lit)
    bool bakeFront_ = true;
    bool bakeBlend_ = false;
    // slot -1 is the base colour image, otherwise a MapSlot.
    unsigned textureFor(Id mat, int slot = -1) const;
    QOpenGLShaderProgram* surfaceProgram(const Material& m);
    // Draws one side of a batch with the PBR renderer.
    void drawSurfaceSide(const Batch& b, const Material& mat, Id matId, const Camera& cam, const RenderStyle& st, const Mat4& model,
                         float fade, float alpha);
    void updateLights(const ModelState& ms);
    void setLightUniforms(QOpenGLShaderProgram* p);
    void drawObjects(const Document& doc, const Camera& cam, double dpr);
    // Sun shadow map from the given meshes (with their world transforms).
    void renderShadowMap(const std::vector<std::pair<const MeshGpu*, Mat4>>& casters, const Vec3& mn, const Vec3& mx);
    void setShadowUniforms(QOpenGLShaderProgram* p);
    // Cinematic: the scene's triangles for ray traced shadows, and light rays.
    void uploadRayScene(const std::vector<std::pair<const MeshGpu*, Mat4>>& casters);
    bool renderSceneDepth(const std::vector<std::pair<const MeshGpu*, Mat4>>& meshes, const Camera& cam);
    void drawLightRays(const std::vector<std::pair<const MeshGpu*, Mat4>>& meshes, const Camera& cam, const RenderStyle& st, bool haveDepth);
    void drawShadowCasters(unsigned fbo, int size, const Mat4& vp, const std::vector<std::pair<const MeshGpu*, Mat4>>& casters);
    bool ensureNearShadowMap();
    void renderNearShadowMap(const std::vector<std::pair<const MeshGpu*, Mat4>>& casters, const Camera& cam, const Vec3& mn, const Vec3& mx);
    void updateSun(const RenderStyle& st);
    // Screen-space ambient occlusion multiplied over the faces drawn so far.
    void drawAmbientOcclusion(const std::vector<std::pair<const MeshGpu*, Mat4>>& meshes, const Camera& cam);
    bool ensureAoTargets(int w, int h);
    void freeAoTargets();

    std::unique_ptr<QOpenGLShaderProgram> faceProg_, lineProg_, skyProg_, flatProg_, depthProg_, aoProg_, aoBlendProg_, volumeProg_;
    RayScene rayScene_;
    unsigned rtTbo_[3] = {}, rtTex_[3] = {};
    uint64_t rtUploadedRev_ = 0;
    int rtInstBase_ = 0;
    bool rtOn_ = false;
    double rtEps_ = 1e-3;
    unsigned aoDepthFbo_ = 0, aoFbo_ = 0, aoDepthTex_ = 0, aoTex_ = 0;
    int aoW_ = 0, aoH_ = 0;
    unsigned shadowFbo_ = 0, shadowTex_ = 0;
    bool shadowsOn_ = false; // shadow map valid for this frame
    Mat4 lightVP_;
    shading::Environment env_;          // the sun and the sky of this frame (Animus' render/Shading.h)
    Vec3 lightDir_;                     // towards the light of this frame
    bool sunOn_ = false;                // sun lighting (otherwise the plain modelling light)
    Vec3 sunColor_;
    double daylight_ = 1;               // brightness of the sky, 0..1
    void setEnvironmentUniforms(QOpenGLShaderProgram* p);
    bool culling_ = false;              // back faces are not drawn this frame
    double shadowBias_ = 0;
    bool softShadows_ = false, nearOn_ = false;
    double nearShadowRadius_ = 40.0, nearBias_ = 0, penumbra_ = 0, shadowSearch_ = 0;
    Mat4 nearVP_;
    unsigned nearFbo_ = 0, nearTex_ = 0, rawSampler_ = 0;
    unsigned dynVao_ = 0, dynVbo_ = 0;    // lines (pos3 + color4)
    unsigned flatVao_ = 0, flatVbo_ = 0;  // overlay triangles (pos3)
    unsigned skyVao_ = 0;
    bool initialized_ = false;
    int vpW_ = 1, vpH_ = 1; // framebuffer size in device pixels

    uint64_t builtMatRevision_ = 0;
    MeshGpu top_;
    std::map<Id, MeshGpu> defs_;
    std::map<std::pair<Id, int>, GpuTex> textures_;
    std::map<std::string, std::unique_ptr<QOpenGLShaderProgram>> surfaceProgs_; // by source; null = does not compile
    std::map<std::string, QString> surfaceLogs_;
    std::map<std::string, std::vector<ShaderProp>> surfaceProps_;
    // a shader that moves its surface (displace()): its depth-only program, for the shadow and depth passes
    std::map<std::string, std::unique_ptr<QOpenGLShaderProgram>> displaceDepthProgs_;   // by source; null = none
    const Document* frameDoc_ = nullptr;   // (the document being drawn: the depth passes find batches' materials in it)
    QOpenGLShaderProgram* displaceDepthProgram(const Material& m);
    void setShaderProps(QOpenGLShaderProgram* p, const Material& mat, Id matId, bool bindMaps);
    // depth only, moved as its material's shader moves it (else the plain depth program); vp: the view's
    void drawBatchDepth(const Batch& b, const Mat4& vp, const Mat4& xf);
    std::unique_ptr<QOpenGLShaderProgram> pbrProg_; // the standard PBR shader
    QElapsedTimer clock_;
    bool animated_ = false;
    int lightCount_ = 0;
    shading::LightUniforms lights_;
};

} // namespace forma
