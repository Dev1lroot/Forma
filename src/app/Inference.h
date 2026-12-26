// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - inference engine: snaps the cursor to endpoints, midpoints,
// edges, faces, axis directions and "from point" alignments. Components
// (other than the moved ones) offer the same snaps as loose geometry.
#pragma once

#include "core/Components.h"
#include "core/Document.h"
#include "render/Camera.h"
#include "render/Renderer.h"

#include <map>
#include <unordered_map>
#include <optional>
#include <set>
#include <string>

namespace forma {

struct InferenceResult {
    enum Type {
        None, Free, Ground, Endpoint, Midpoint, OnEdge, OnFace, Origin, AxisX, AxisY, AxisZ,
        Locked, FromPoint, OnGuide, GuidePoint, Intersection, OnPlane,
        AlongEdge,     // from the reference point along an edge there (or its extension)
        Parallel,      // parallel to the last hovered edge
        Perpendicular, // perpendicular to the last hovered edge
        FaceNormal,    // perpendicular to the last hovered face
        OnIntersection, // on the line where two faces cut through each other (no edge there)
        Angle           // Shift held: at a whole step of degrees from the base edge
    };
    Type type = None;
    Vec3 p;
    Id vertex = kNone, edge = kNone, face = kNone; // loose geometry only
    // The edge snapped to (also set for edges of components).
    bool hasEdge = false;
    Vec3 edgeA, edgeB;
    bool hasLine = false; // dotted inference line to draw
    Vec3 lineA, lineB;
    Color lineColor;
    Vec3 dir;             // direction inferred (axis / edge) for shift-locking
    bool hasDir = false;
    double angleDeg = 0;  // Angle: the stepped angle to the base edge
    bool square = false;  // Perpendicular: square to an edge the line starts from
    std::string label() const;
    bool isSnap() const { return type == Endpoint || type == Midpoint || type == Origin || type == GuidePoint || type == Intersection; }
};

struct PickResult {
    Id face = kNone, edge = kNone, vertex = kNone;
    Id instance = kNone; // component instance (top level only)
    Id object = kNone;   // light or camera marker (only from the tools that select)
    Vec3 p;
    double t = 1e300;
};

class InferenceEngine {
public:
    struct Options {
        std::optional<Vec3> ref;     // reference point (start of the line, base point...)
        std::optional<Vec3> lockDir; // locked direction through ref
        int lockAxis = -1;           // 0/1/2 when lockDir is a world axis
        std::optional<Plane> plane;  // constrain result to this plane
        const std::set<Id>* excludeVerts = nullptr; // geometry being moved
        bool axes = true;            // axis inference from ref
        // Direction of the edge the line starts from (its midpoint or a point
        // on it, or the previous segment): square to it is inferred, and with
        // angleStepDeg > 0 the direction steps by that many degrees from it.
        std::optional<Vec3> baseDir;
        // Lines from ref square (90 degrees) to the edges meeting there; empty
        // derives them from baseDir alone.
        std::vector<Vec3> squareDirs;
        double angleStepDeg = 0;
        double snapPx = 10.0;
    };

    InferenceEngine(const Document& doc, const Camera& cam) : doc_(doc), cam_(cam) {}
    // Light blue-green: a line square (90 degrees) to the edge it starts from.
    static Color squareColor() { return Color::rgb8(0, 190, 210); }

    InferenceResult infer(double px, double py, const Options& opt);
    // A tool moving geometry live (Move, Rotate, Scale) changes the mesh on every mouse move, but what moves is
    // excluded from snapping: the mesh's caches (boxes, trees, screen index) stay as they are until it lets go
    // (nullptr), rather than being built again over the whole mesh at each move.
    void holdStill(const Mesh* m) { held_ = m; }
    // Faces of the mesh being edited that the line through p along dir crosses (by their boxes; any order).
    std::vector<Id> facesAlong(const Vec3& p, const Vec3& dir) const;
    PickResult pick(double px, double py, double edgeTolPx = 6.0, const std::set<Id>* excludeVerts = nullptr) const;
    Id pickFace(double px, double py, double* tOut = nullptr, const std::set<Id>* excludeVerts = nullptr) const;
    // World normal of the front-most face under the cursor, loose or of a
    // component (zero if there is none).
    Vec3 faceNormalAt(double px, double py, const std::set<Id>* excludeVerts = nullptr) const;
    // Front-most face under the cursor, loose or of a component: where the
    // cursor ray hits it and its world normal. False if there is none.
    bool faceUnder(double px, double py, const std::set<Id>* excludeVerts, Vec3& point, Vec3& normal) const;
    Id pickEdge(double px, double py, double tolPx, const std::set<Id>* excludeVerts = nullptr) const;
    // A face (loose or of a component) a point lies on, in world space.
    struct SurfaceAt {
        Plane plane;             // the face's plane (normal = its front)
        bool onEdge = false;     // the point is on the face's outline...
        Vec3 edgeDir;            // ...along this outline edge (at a corner: one of the two)
        bool hasNearest = false; // nearest straight (not arc/circle) outline edge to the point
        Vec3 nearestDir;
        std::vector<std::pair<Vec3, Vec3>> outline; // the face's outline edges (all loops)
    };
    // Faces that contain p (inside or on their outline): the face under a
    // point, both faces along an edge, every face around a corner. Faces of
    // components count when they are near the cursor (px, py).
    std::vector<SurfaceAt> surfacesAt(const Vec3& p, double px, double py) const;
    int pickGuide(double px, double py, double tolPx) const;
    // Loose edges (of the mesh being edited) with a visible part within
    // radiusPx of the cursor: an eraser brush. What is behind a face (loose or
    // of a component) is left out unless X-ray or back edges show it. Soft
    // edges count with includeSoft (or when hidden geometry is shown).
    std::vector<Id> edgesInBrush(double px, double py, double radiusPx, bool includeSoft = false) const;
    // The component under the cursor if nothing loose is in front of it.
    Id pickInstanceInFront(double px, double py) const;
    // Closest component instance at the level being edited under the cursor;
    // normalOut receives the world normal of the face hit (zero for an edge).
    // With hitOut: which face of which definition was hit (face kNone for an edge), and on which side.
    struct InstanceFaceHit {
        Id def = kNone, face = kNone;
        bool front = true;
    };
    Id pickInstance(double px, double py, double* tOut = nullptr, Vec3* normalOut = nullptr, InstanceFaceHit* hitOut = nullptr) const;
    // Light or camera whose marker is under the cursor (none while a component is open).
    Id pickObject(double px, double py, double tolPx = 14.0) const;
    // The point entity (an instance with no geometry: func_audio, func_origin) whose marker is under the cursor.
    Id pickPointEntity(double px, double py, double tolPx = 14.0) const;
    // Instances being moved by a tool: not picked, snapped to or occluding.
    std::set<Id> ignoredInstances;
    void addPreview(const InferenceResult& r, Preview& pv) const;
    void resetMemory() {
        remembered_.reset();
        rememberedEdge_.reset();
        rememberedNormal_.reset();
    }
    double pixelDistance(const Vec3& p, double px, double py) const;

private:
    struct Segment {
        Vec3 a, b;
    };
    // Closest visible edge near the cursor, loose or of a component.
    struct EdgeHit {
        Segment seg;
        Id edge = kNone; // loose edge id (kNone for a component edge)
        Vec3 p;          // point on the edge under the cursor
        bool intersection = false; // a face/face intersection line, not an edge
    };
    // A face in world space: loose (xf identity) or of a placed component.
    struct FaceRef {
        const Mesh* mesh = nullptr;
        Id face = kNone;
        Mat4 xf, inv;
        Plane plane; // world
        bool active = false; // a face of the mesh being edited (face is its id there)
    };
    // Faces of the mesh being edited and of every placement whose box could
    // come within tolPx of the cursor (the others cannot be hit or snapped to).
    std::vector<FaceRef> worldFaces(const std::set<Id>* excludeVerts, double px, double py, double tolPx) const;
    // Bounding boxes of a mesh and of each of its faces (in its own
    // coordinates), cached until the mesh changes: what is nowhere near the
    // cursor is skipped without testing its faces, edges and vertices.
    struct Box {
        Vec3 mn, mx;
    };
    struct MeshBoxes {
        uint64_t revision = 0;
        bool any = false;
        Box all;
        std::vector<Box> faces;
    };
    const MeshBoxes& boxesOf(const Mesh& m) const;
    const Mesh* held_ = nullptr;
    // A cache made at revision rev still serves m: unchanged, or held still while what moves is excluded.
    // (by its shape's revision: painting its faces changes none of what these caches hold)
    bool fresh(const Mesh& m, uint64_t rev) const { return rev == m.shapeRevision() || (held_ == &m && rev != 0); }
    // The box, placed by xf, projects within tolPx of the cursor (true when
    // it reaches behind the camera: not worth working out).
    bool boxNearCursor(const Box& b, const Mat4& xf, double px, double py, double tolPx) const;
    static bool rayHitsBox(const Box& b, const Ray& r);
    // A placement could have a point at p (world), within tol.
    bool boxContains(const Box& b, const Mat4& xf, const Vec3& p, double tol) const;
    mutable std::unordered_map<const Mesh*, MeshBoxes> boxes_;
    // What can project within a square of tolPx around the cursor: four
    // planes (a, b, c, d with a*x + b*y + c*z + d >= 0 inside) through the
    // camera. Moved into a placement's own coordinates by toLocal, it picks
    // out of a mesh's Bvh only what lies near the cursor.
    struct Frustum {
        double p[4][4];
    };
    Frustum cursorFrustum(double px, double py, double tolPx) const;
    static Frustum toLocal(const Frustum& f, const Mat4& xf);
    static bool boxInFrustum(const Box& b, const Frustum& f);
    // Bounding-volume tree over a mesh's vertices, edges or faces (in its own
    // coordinates), shared by every placement of the mesh and kept until it
    // changes: a query visits only the elements whose box passes the test.
    struct Bvh {
        struct Node {
            Box box;
            uint32_t first = 0, count = 0; // leaf: items [first, first + count); inner: children first, first + 1
        };
        std::vector<Node> nodes;
        std::vector<Id> ids;    // items, leaf by leaf
        std::vector<Box> boxes; // their boxes, in the same order
    };
    struct MeshBvh {
        bool built = false;
        uint64_t revision = 0;
        size_t nv = 0, ne = 0, nf = 0;
        Bvh verts, edges, faces;
    };
    mutable std::unordered_map<const Mesh*, MeshBvh> bvh_;
    const MeshBvh& bvhOf(const Mesh& m) const;
    static void buildBvhNode(Bvh& b, const std::vector<Box>& boxes, const std::vector<Vec3>& centres,
                             std::vector<uint32_t>& order, uint32_t node, uint32_t lo, uint32_t hi, int split);
    template <class Test, class Visit>
    static void queryBvh(const Bvh& b, Test&& test, Visit&& visit);
    // Every item of b whose box is inside the frustum (local to the mesh).
    template <class Visit>
    static void queryFrustum(const Bvh& b, const Frustum& local, Visit&& visit) {
        queryBvh(b, [&](const Box& x) { return boxInFrustum(x, local); }, visit);
    }
    // Any of a placement (its mesh's box, placed) can project inside f.
    bool nearCursor(const PlacedInstance& p, const Frustum& f) const {
        const MeshBoxes& b = boxesOf(sourceMesh(p));
        return b.any && boxInFrustum(b.all, toLocal(f, p.xf));
    }
    // Where the mesh being edited lands on screen: its vertices projected
    // once, and its vertices, edges and faces binned by screen box in a grid
    // of cells. Rebuilt when the mesh or the camera changes, so a mouse move
    // tests only what lies near the cursor instead of the whole mesh (a big
    // loose terrain has hundreds of thousands of edges and faces). While only
    // the camera moves (zooming, orbiting: a pick at each step) the mesh's
    // tree serves instead, which no camera changes: nearby() chooses.
    struct ScreenIndex {
        const Mesh* mesh = nullptr;
        uint64_t revision = 0;
        size_t nv = 0, ne = 0, nf = 0;
        Mat4 vp;
        int width = 0, height = 0;
        bool perspective = false, built = false;
        double x0 = 0, y0 = 0; // top-left of the grid (it reaches past the viewport)
        int cols = 0, rows = 0;
        std::vector<double> sx, sy;
        std::vector<uint8_t> front; // the vertex projects (is not behind the camera)
        struct Bins {
            std::vector<uint32_t> start; // cell c holds ids[start[c] .. start[c+1])
            std::vector<Id> ids;
            std::vector<Id> always; // partly behind the camera, or too big to bin: always tested
        };
        Bins verts, edges, faces;
    };
    enum class Kind { Vert, Edge, Face };
    static constexpr double kCellPx = 24.0, kMarginPx = 48.0;
    mutable ScreenIndex screen_;
    mutable std::vector<uint32_t> stamp_;
    mutable uint32_t stampGen_ = 0;
    bool screenServes(const Mesh& m, bool anyCamera) const; // screen_ holds this mesh as it is, seen as it is (or from anywhere)
    const ScreenIndex& screenIndex() const;
    // Ids (ascending) of the active mesh's vertices, edges or faces whose
    // screen box comes within tolPx of the cursor: nothing farther can be
    // within tolPx of it, nor hit by its ray. Everything when the cursor is
    // off the grid. What lies wholly behind the camera is left out.
    std::vector<Id> nearby(Kind k, double px, double py, double tolPx) const;
    bool rayHitsFace(const FaceRef& f, const Ray& r, double& t) const;
    bool faceContains(const FaceRef& f, const Vec3& worldP) const;
    // Where the face-face intersection line under the cursor runs inside both
    // faces; seg is that piece and p the point nearest the cursor.
    bool pickIntersection(double px, double py, double tolPx, const std::vector<FaceRef>& faces, EdgeHit& hit) const;
    // Front-most face under the cursor (index into faces, -1 if none).
    int frontFace(const std::vector<FaceRef>& faces, const Ray& r, double& t) const;
    std::optional<EdgeHit> ix_; // intersection line near the cursor (set per infer call)
    // Where three faces (of different objects, or cutting through each other)
    // meet near the cursor with no vertex there: a corner to snap to. Only
    // closer than tolPx and not hidden behind the face at tFront.
    // The face's outline, projected, covers the cursor or passes within tolPx of it.
    bool outlineNearCursor(const FaceRef& F, double px, double py, double tolPx) const;
    bool pickCorner(double px, double py, double tolPx, const std::vector<FaceRef>& faces, double tFront, Vec3& out) const;
    bool pickAnyEdge(double px, double py, double tolPx, const std::set<Id>* excludeVerts, double tFace, EdgeHit& hit) const;
    bool snapsTo(const PlacedInstance& p) const;
    // What offers snaps besides the mesh being edited: the placed components and,
    // while a component is open, the model's loose geometry around it (def kNone).
    const std::vector<PlacedInstance>& snapSources() const { return *sourcesMemo_; }
    // Every placement (placedInstances); valid inside a PlacedScope.
    const std::vector<PlacedInstance>& placedAll() const { return *placedMemo_; }
    // Works the placements out once (the document does not change during a
    // query; a big world has thousands of them) for as long as the outermost
    // scope lasts.
    struct PlacedScope {
        const InferenceEngine& e;
        bool owner;
        explicit PlacedScope(const InferenceEngine& eng);
        ~PlacedScope();
    };
    mutable std::optional<std::vector<PlacedInstance>> placedMemo_, sourcesMemo_;
    const Mesh& sourceMesh(const PlacedInstance& p) const {
        return p.def == kNone ? doc_.state.mesh : doc_.state.defs[p.def].mesh;
    }
    // X-ray or back edges on: geometry behind faces can be snapped to.
    bool seeThrough() const { return doc_.style.xray || doc_.style.backEdges; }
    bool excluded(Id v, const Options& o) const { return o.excludeVerts && o.excludeVerts->count(v); }
    // pickEdge with the nearest face hit distance already known (for occlusion).
    Id pickEdgeT(double px, double py, double tolPx, const std::set<Id>* excludeVerts, double tFace) const;
    Vec3 freePoint(const Ray& r, const Options& o) const;

    const Document& doc_;
    const Camera& cam_;
    std::optional<Vec3> remembered_; // last hovered endpoint for "from point" inference
    std::optional<Segment> rememberedEdge_; // last hovered edge for "parallel" inference
    std::optional<Vec3> rememberedNormal_;  // last hovered face for "perpendicular to face"
};

} // namespace forma
