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
    Id pickInstance(double px, double py, double* tOut = nullptr, Vec3* normalOut = nullptr) const;
    // Light or camera whose marker is under the cursor (none while a component is open).
    Id pickObject(double px, double py, double tolPx = 14.0) const;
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
    // The box, placed by xf, projects within tolPx of the cursor (true when
    // it reaches behind the camera: not worth working out).
    bool boxNearCursor(const Box& b, const Mat4& xf, double px, double py, double tolPx) const;
    static bool rayHitsBox(const Box& b, const Ray& r);
    // A placement could have a point at p (world), within tol.
    bool boxContains(const Box& b, const Mat4& xf, const Vec3& p, double tol) const;
    // Any of a placement (its mesh's box, placed) projects within tolPx of the cursor.
    bool nearCursor(const PlacedInstance& p, double px, double py, double tolPx) const {
        const MeshBoxes& b = boxesOf(sourceMesh(p));
        return b.any && boxNearCursor(b.all, p.xf, px, py, tolPx);
    }
    mutable std::unordered_map<const Mesh*, MeshBoxes> boxes_;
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
    // World-space hard edges of the instances that offer snaps (cached).
    const std::vector<Segment>& instanceEdges(int index, const PlacedInstance& p) const;
    bool snapsTo(const PlacedInstance& p) const;
    // What offers snaps besides the mesh being edited: the placed components and,
    // while a component is open, the model's loose geometry around it (def kNone).
    std::vector<PlacedInstance> snapSources() const;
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
    struct CachedEdges {
        uint64_t revision = 0;
        Mat4 xf;
        std::vector<Segment> edges;
    };
    mutable std::map<Id, CachedEdges> instEdges_;
};

} // namespace forma
