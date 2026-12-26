// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - measuring solids: how far apart two are, how thick one's walls are, what a plane cuts out of one.
#pragma once

#include "core/Math.h"
#include "core/Mesh.h"

#include <array>
#include <memory>
#include <vector>

namespace forma {
using namespace animus;

// The triangles of a mesh placed in the model, in a box tree. The triangles are copied: the mesh may change after.
class TriangleTree {
public:
    TriangleTree(const Mesh& m, const Mat4& xf);
    ~TriangleTree();
    bool empty() const { return tris_.empty(); }
    size_t size() const { return tris_.size(); }

    // The least distance to another's surface (0 where they cross or touch) and where, on each.
    struct Gap {
        double distance = 1e300;
        Vec3 a, b;
    };
    Gap gapTo(const TriangleTree& other) const;
    // Whether a point is inside the closed surface.
    bool inside(const Vec3& p) const;

    // The wall at each triangle's middle: how far straight in the other side is. Where the surface does not close
    // behind it there is none.
    struct Wall {
        double thickness = 0;
        Vec3 at;
        double area = 0;
    };
    std::vector<Wall> walls() const;

    // The plane's cut: loose segments.
    std::vector<std::array<Vec3, 2>> section(const Vec3& origin, const Vec3& normal) const;

private:
    struct Tri {
        Vec3 p[3];
    };
    struct Node {
        Vec3 lo, hi;
        int first = 0, count = 0;   // (a leaf: count triangles; else its children are at first and first + 1)
    };
    void build(int node, int first, int count);
    double ray(const Vec3& o, const Vec3& d, double from, int* hits) const;
    std::vector<Tri> tris_;
    std::vector<Node> nodes_;
};

} // namespace forma
