#include "MeshSlicer.h"
#include <unordered_map>
#include <cmath>
#include <algorithm>
#include <cfloat>

using namespace DirectX;

namespace
{
    // A vertex closer to the plane than this counts as "on" the plane. Such vertices make
    // zero-length cut segments and break the outline loops, so the plane is nudged instead.
    const float PLANE_EPS      = 1e-5f;  // metres
    const float PLANE_NUDGE    = 4e-5f;  // how far the plane is moved per retry
    const int   MAX_NUDGES     = 8;
    // Cut points closer than this are the same point (the two triangles sharing an edge
    // compute the same crossing point, up to float rounding).
    const float WELD_CELL      = 1e-4f;
    // Cross products smaller than this are treated as zero (collinear / degenerate).
    const float AREA_EPS       = 1e-12f;

    XMFLOAT3 Sub(const XMFLOAT3& a, const XMFLOAT3& b) { return XMFLOAT3(a.x - b.x, a.y - b.y, a.z - b.z); }
    float    Dot(const XMFLOAT3& a, const XMFLOAT3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    XMFLOAT3 Cross(const XMFLOAT3& a, const XMFLOAT3& b)
    {
        return XMFLOAT3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
    }
    XMFLOAT3 Normalize(const XMFLOAT3& a)
    {
        float l = sqrtf(Dot(a, a));
        return (l > 0.0f) ? XMFLOAT3(a.x / l, a.y / l, a.z / l) : a;
    }

    // Vertex on the edge a-b at parameter t (0 = a, 1 = b).
    MeshSlicer::Vertex LerpVertex(const MeshSlicer::Vertex& a, const MeshSlicer::Vertex& b, float t)
    {
        MeshSlicer::Vertex v;
        v.pos    = XMFLOAT3(a.pos.x + (b.pos.x - a.pos.x) * t, a.pos.y + (b.pos.y - a.pos.y) * t, a.pos.z + (b.pos.z - a.pos.z) * t);
        v.normal = Normalize(XMFLOAT3(a.normal.x + (b.normal.x - a.normal.x) * t, a.normal.y + (b.normal.y - a.normal.y) * t,
                                      a.normal.z + (b.normal.z - a.normal.z) * t));
        v.uv     = XMFLOAT2(a.uv.x + (b.uv.x - a.uv.x) * t, a.uv.y + (b.uv.y - a.uv.y) * t);
        return v;
    }

    void AddTri(MeshSlicer::Mesh& m, const MeshSlicer::Vertex& a, const MeshSlicer::Vertex& b, const MeshSlicer::Vertex& c)
    {
        uint32_t base = (uint32_t)m.verts.size();
        m.verts.push_back(a); m.verts.push_back(b); m.verts.push_back(c);
        m.indices.push_back(base); m.indices.push_back(base + 1); m.indices.push_back(base + 2);
    }

    // ---- cut outline: segments -> welded points -> closed loops ----
    struct Outline
    {
        std::vector<XMFLOAT3> points;                 // welded cut points
        std::vector<std::pair<int, int>> edges;       // segments between point ids
        std::unordered_map<long long, int> lookup;    // grid cell -> point id

        int PointId(const XMFLOAT3& p)
        {
            // Hash the grid cell of the point. Two crossings of the same mesh edge land in
            // the same cell (a point exactly on a cell border could split, but the plane
            // nudge keeps crossings away from vertices, and the cell is far below model detail).
            const long long CELL_RANGE = 1 << 20;     // cells per axis in the key (+-~100 m at 1e-4)
            long long ix = (long long)floorf(p.x / WELD_CELL) & (CELL_RANGE - 1);
            long long iy = (long long)floorf(p.y / WELD_CELL) & (CELL_RANGE - 1);
            long long iz = (long long)floorf(p.z / WELD_CELL) & (CELL_RANGE - 1);
            long long key = (ix << 40) | (iy << 20) | iz;
            auto it = lookup.find(key);
            if (it != lookup.end()) return it->second;
            int id = (int)points.size();
            points.push_back(p);
            lookup[key] = id;
            return id;
        }
        void AddSegment(const XMFLOAT3& a, const XMFLOAT3& b)
        {
            int ia = PointId(a), ib = PointId(b);
            if (ia != ib) edges.push_back({ ia, ib });   // zero-length segment = no outline
        }

        // Walk the segments into closed loops. On a closed mesh every cut point has exactly
        // two segments (the two triangles sharing the cut edge), so the walk is unambiguous.
        // Direction does not matter here: the loop is re-oriented when it is triangulated.
        std::vector<std::vector<int>> Loops() const
        {
            std::vector<std::vector<int>> adj(points.size());
            for (int e = 0; e < (int)edges.size(); ++e)
            {
                adj[edges[e].first].push_back(e);
                adj[edges[e].second].push_back(e);
            }
            std::vector<bool> used(edges.size(), false);
            std::vector<std::vector<int>> loops;
            for (int e0 = 0; e0 < (int)edges.size(); ++e0)
            {
                if (used[e0]) continue;
                used[e0] = true;
                std::vector<int> loop{ edges[e0].first };
                int start = edges[e0].first, cur = edges[e0].second;
                while (cur != start)
                {
                    loop.push_back(cur);
                    int next = -1;
                    for (int e : adj[cur])
                        if (!used[e]) { used[e] = true; next = (edges[e].first == cur) ? edges[e].second : edges[e].first; break; }
                    if (next < 0) break;                  // open outline (mesh not closed): drop it
                    cur = next;
                }
                if (cur == start && loop.size() >= 3) loops.push_back(loop);
            }
            return loops;
        }
    };

    // ---- ear clipping (search: "ear clipping triangulation", JP: mimi-kiri-hou) ----
    // An "ear" = three consecutive corners (a, b, c) where b is convex and no other corner
    // lies inside triangle abc. Cutting it off leaves a polygon with one corner fewer;
    // repeat until a triangle remains. O(n^2), fine for a cross-section of a few hundred points.
    float Cross2(const XMFLOAT2& o, const XMFLOAT2& a, const XMFLOAT2& b)
    {
        return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
    }
    bool InTriangle(const XMFLOAT2& p, const XMFLOAT2& a, const XMFLOAT2& b, const XMFLOAT2& c)
    {
        // counter-clockwise triangle: inside = left of all three edges
        return Cross2(a, b, p) > AREA_EPS && Cross2(b, c, p) > AREA_EPS && Cross2(c, a, p) > AREA_EPS;
    }

    // Triangulate a simple polygon. 'poly' holds 2D points; output triangles index into it,
    // all counter-clockwise.
    void EarClip(const std::vector<XMFLOAT2>& poly, std::vector<int>& outTris)
    {
        std::vector<int> idx(poly.size());
        for (int i = 0; i < (int)poly.size(); ++i) idx[i] = i;

        // Make the polygon counter-clockwise (shoelace formula = twice the signed area).
        float area2 = 0.0f;
        for (size_t i = 0; i < poly.size(); ++i)
        {
            const XMFLOAT2& a = poly[i];
            const XMFLOAT2& b = poly[(i + 1) % poly.size()];
            area2 += a.x * b.y - b.x * a.y;
        }
        if (area2 < 0.0f) std::reverse(idx.begin(), idx.end());

        int guard = (int)(idx.size() * idx.size()) + 8;   // an ear always exists for a simple polygon; this only stops bad input
        while (idx.size() > 3 && guard-- > 0)
        {
            bool clipped = false;
            const int n = (int)idx.size();
            for (int i = 0; i < n; ++i)
            {
                int ia = idx[(i + n - 1) % n], ib = idx[i], ic = idx[(i + 1) % n];
                const XMFLOAT2 &a = poly[ia], &b = poly[ib], &c = poly[ic];
                float turn = Cross2(a, b, c);
                if (fabsf(turn) <= AREA_EPS) { idx.erase(idx.begin() + i); clipped = true; break; }  // collinear corner: drop it
                if (turn < 0.0f) continue;                                                           // reflex corner: not an ear
                bool empty = true;
                for (int k = 0; k < n && empty; ++k)
                {
                    int ik = idx[k];
                    if (ik == ia || ik == ib || ik == ic) continue;
                    if (InTriangle(poly[ik], a, b, c)) empty = false;
                }
                if (!empty) continue;
                outTris.push_back(ia); outTris.push_back(ib); outTris.push_back(ic);
                idx.erase(idx.begin() + i);
                clipped = true;
                break;
            }
            if (!clipped) break;                       // self-intersecting outline: fall back to a fan below
        }
        // The last triangle, or a fan over whatever could not be clipped (bad input only).
        for (size_t i = 1; i + 1 < idx.size(); ++i)
        {
            outTris.push_back(idx[0]); outTris.push_back(idx[i]); outTris.push_back(idx[i + 1]);
        }
    }

    // ---- caps with holes (2026-12-16) ----
    // A hollow part (the breastplate = a closed shell around the torso) cut through gives TWO loops, one inside
    // the other: the cut face is a RING. Filling each loop on its own filled the hole too, right on top of the
    // torso's cut face = two caps on one plane = z-fighting. So: loops nested an odd number of times are holes,
    // and each hole is joined to the loop around it by a "bridge" (two coincident edges) into one simple polygon
    // that ear clipping can handle. Search: "ear clipping with holes" / "polygon hole bridging" (Eberly).

    float SignedArea2(const std::vector<XMFLOAT2>& p)   // shoelace formula: > 0 = counter-clockwise
    {
        float a = 0.0f;
        for (size_t i = 0; i < p.size(); ++i) { const XMFLOAT2& s = p[i]; const XMFLOAT2& t = p[(i + 1) % p.size()]; a += s.x * t.y - t.x * s.y; }
        return a;
    }

    bool PointInPolygon(const XMFLOAT2& q, const std::vector<XMFLOAT2>& p)   // even-odd rule (ray toward +x)
    {
        bool in = false;
        for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
            if ((p[i].y > q.y) != (p[j].y > q.y) && q.x < (p[j].x - p[i].x) * (q.y - p[i].y) / (p[j].y - p[i].y) + p[i].x)
                in = !in;
        return in;
    }

    // Proper crossing only: an edge that merely TOUCHES the bridge at its end (the bridge's own end point) is not a
    // crossing -- the cross products there are 0, so each side must be strictly + or strictly -.
    bool SegmentsCross(const XMFLOAT2& a, const XMFLOAT2& b, const XMFLOAT2& c, const XMFLOAT2& d)
    {
        const float d1 = Cross2(a, b, c), d2 = Cross2(a, b, d), d3 = Cross2(c, d, a), d4 = Cross2(c, d, b);
        auto opposite = [](float s, float t) { return (s > AREA_EPS && t < -AREA_EPS) || (s < -AREA_EPS && t > AREA_EPS); };
        return opposite(d1, d2) && opposite(d3, d4);
    }

    // One cap polygon: indices into the outline's points + their 2D positions on the plane.
    struct CapPoly { std::vector<int> ids; std::vector<XMFLOAT2> pts; };

    // Group the loops into outer boundaries with their holes, and bridge every hole into its boundary.
    std::vector<CapPoly> BuildCapPolys(const std::vector<CapPoly>& loops)
    {
        const int n = (int)loops.size();
        std::vector<int> depth(n, 0), parent(n, -1);
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j)
                if (i != j && PointInPolygon(loops[i].pts[0], loops[j].pts))
                {
                    ++depth[i];
                    // the tightest loop around it = the one around it with the smallest area
                    if (parent[i] < 0 || fabsf(SignedArea2(loops[j].pts)) < fabsf(SignedArea2(loops[parent[i]].pts))) parent[i] = j;
                }

        std::vector<CapPoly> out;
        for (int o = 0; o < n; ++o)
        {
            if (depth[o] % 2 != 0) continue;   // a hole: bridged into its boundary below
            CapPoly poly = loops[o];
            if (SignedArea2(poly.pts) < 0.0f) { std::reverse(poly.ids.begin(), poly.ids.end()); std::reverse(poly.pts.begin(), poly.pts.end()); }   // boundary CCW

            std::vector<CapPoly> holes;
            for (int h = 0; h < n; ++h)
                if (parent[h] == o && depth[h] == depth[o] + 1)
                {
                    CapPoly hp = loops[h];
                    if (SignedArea2(hp.pts) > 0.0f) { std::reverse(hp.ids.begin(), hp.ids.end()); std::reverse(hp.pts.begin(), hp.pts.end()); }   // holes CW
                    holes.push_back(hp);
                }
            // rightmost hole first (each bridge then stays clear of the holes still waiting)
            std::sort(holes.begin(), holes.end(), [](const CapPoly& a, const CapPoly& b) {
                float ax = a.pts[0].x, bx = b.pts[0].x;
                for (const XMFLOAT2& p : a.pts) ax = (std::max)(ax, p.x);
                for (const XMFLOAT2& p : b.pts) bx = (std::max)(bx, p.x);
                return ax > bx; });

            for (size_t hi = 0; hi < holes.size(); ++hi)
            {
                const CapPoly& hole = holes[hi];
                int m = 0;   // the hole's rightmost point
                for (int k = 1; k < (int)hole.pts.size(); ++k) if (hole.pts[k].x > hole.pts[m].x) m = k;
                const XMFLOAT2 M = hole.pts[m];
                // the nearest boundary point that M can see: the bridge M-P crosses no edge of the boundary or of any hole
                int best = -1; float bestD = FLT_MAX;
                for (int k = 0; k < (int)poly.pts.size(); ++k)
                {
                    const XMFLOAT2 P = poly.pts[k];
                    const float dx = P.x - M.x, dy = P.y - M.y, d = dx * dx + dy * dy;
                    if (d >= bestD) continue;
                    bool clear = true;
                    for (size_t e = 0; e < poly.pts.size() && clear; ++e)
                        if (SegmentsCross(M, P, poly.pts[e], poly.pts[(e + 1) % poly.pts.size()])) clear = false;
                    for (size_t h2 = hi; h2 < holes.size() && clear; ++h2)
                        for (size_t e = 0; e < holes[h2].pts.size() && clear; ++e)
                            if (SegmentsCross(M, P, holes[h2].pts[e], holes[h2].pts[(e + 1) % holes[h2].pts.size()])) clear = false;
                    if (clear) { best = k; bestD = d; }
                }
                if (best < 0) continue;   // no clear bridge (bad input): leave the hole out rather than break the cap
                // splice: boundary .. P, M, around the hole back to M, P, rest of the boundary
                CapPoly merged;
                for (int k = 0; k <= best; ++k) { merged.ids.push_back(poly.ids[k]); merged.pts.push_back(poly.pts[k]); }
                for (int k = 0; k <= (int)hole.pts.size(); ++k)
                {
                    const int hk = (m + k) % (int)hole.pts.size();
                    merged.ids.push_back(hole.ids[hk]); merged.pts.push_back(hole.pts[hk]);
                }
                for (int k = best; k < (int)poly.pts.size(); ++k) { merged.ids.push_back(poly.ids[k]); merged.pts.push_back(poly.pts[k]); }
                poly = std::move(merged);
            }
            out.push_back(std::move(poly));
        }
        return out;
    }
}

namespace MeshSlicer
{
    int WindingSign(const Mesh& m)
    {
        float sum = 0.0f;
        for (size_t i = 0; i + 2 < m.indices.size(); i += 3)
        {
            const Vertex& a = m.verts[m.indices[i]];
            const Vertex& b = m.verts[m.indices[i + 1]];
            const Vertex& c = m.verts[m.indices[i + 2]];
            XMFLOAT3 g = Cross(Sub(b.pos, a.pos), Sub(c.pos, a.pos));
            XMFLOAT3 n(a.normal.x + b.normal.x + c.normal.x, a.normal.y + b.normal.y + c.normal.y, a.normal.z + b.normal.z + c.normal.z);
            sum += Dot(g, n);
        }
        return (sum >= 0.0f) ? 1 : -1;
    }

    XMFLOAT3 Centroid(const Mesh& m)
    {
        XMFLOAT3 c(0, 0, 0);
        if (m.verts.empty()) return c;
        for (const Vertex& v : m.verts) { c.x += v.pos.x; c.y += v.pos.y; c.z += v.pos.z; }
        float inv = 1.0f / (float)m.verts.size();
        return XMFLOAT3(c.x * inv, c.y * inv, c.z * inv);
    }

    bool Slice(const Mesh& in, const XMFLOAT3& point, const XMFLOAT3& normalIn, Mesh& front, Mesh& back, const CapUv& capUv)
    {
        front = Mesh(); back = Mesh();
        const XMFLOAT3 n = Normalize(normalIn);
        float offset = Dot(n, point);                 // plane: dot(n, p) = offset

        // 1. signed distances (nudge the plane off any vertex lying on it)
        std::vector<float> dist(in.verts.size());
        for (int tries = 0; tries <= MAX_NUDGES; ++tries)
        {
            bool onPlane = false;
            for (size_t i = 0; i < in.verts.size(); ++i)
            {
                dist[i] = Dot(n, in.verts[i].pos) - offset;
                if (fabsf(dist[i]) < PLANE_EPS) onPlane = true;
            }
            if (!onPlane) break;
            offset += PLANE_NUDGE;
        }
        bool anyFront = false, anyBack = false;
        for (float d : dist) { if (d > 0.0f) anyFront = true; else anyBack = true; }
        if (!anyFront || !anyBack) return false;      // the plane misses the mesh

        const int winding = WindingSign(in);
        Outline outline;

        // 2. split every triangle
        for (size_t i = 0; i + 2 < in.indices.size(); i += 3)
        {
            const uint32_t id[3] = { in.indices[i], in.indices[i + 1], in.indices[i + 2] };
            const bool side[3] = { dist[id[0]] > 0.0f, dist[id[1]] > 0.0f, dist[id[2]] > 0.0f };
            const int nFront = (int)side[0] + (int)side[1] + (int)side[2];
            if (nFront == 3) { AddTri(front, in.verts[id[0]], in.verts[id[1]], in.verts[id[2]]); continue; }
            if (nFront == 0) { AddTri(back,  in.verts[id[0]], in.verts[id[1]], in.verts[id[2]]); continue; }

            // the lone vertex = the one whose side differs from the other two
            int lone = 0;
            for (int k = 0; k < 3; ++k)
                if (side[k] != side[(k + 1) % 3] && side[k] != side[(k + 2) % 3]) lone = k;
            // rotate so the order stays a, b, c (keeps the winding)
            const Vertex& A = in.verts[id[lone]];
            const Vertex& B = in.verts[id[(lone + 1) % 3]];
            const Vertex& C = in.verts[id[(lone + 2) % 3]];
            const float dA = dist[id[lone]], dB = dist[id[(lone + 1) % 3]], dC = dist[id[(lone + 2) % 3]];
            const Vertex P = LerpVertex(A, B, dA / (dA - dB));   // crossing on edge A-B
            const Vertex Q = LerpVertex(A, C, dA / (dA - dC));   // crossing on edge A-C

            Mesh& loneSide  = side[lone] ? front : back;
            Mesh& otherSide = side[lone] ? back  : front;
            AddTri(loneSide, A, P, Q);                            // the tip
            AddTri(otherSide, P, B, C);                           // the quad P-B-C-Q as two triangles
            AddTri(otherSide, P, C, Q);
            outline.AddSegment(P.pos, Q.pos);
        }

        // 3. cap every closed loop of the outline
        // 2D basis on the plane: u, v with cross(u, v) = n, so a counter-clockwise
        // triangle in (u, v) faces +n.
        XMFLOAT3 helper = (fabsf(n.y) < 0.9f) ? XMFLOAT3(0, 1, 0) : XMFLOAT3(1, 0, 0);
        XMFLOAT3 u = Normalize(Cross(helper, n));
        XMFLOAT3 v = Cross(n, u);
        const XMFLOAT3 negN(-n.x, -n.y, -n.z);

        std::vector<CapPoly> loops;
        for (const std::vector<int>& loop : outline.Loops())
        {
            CapPoly lp; lp.ids = loop;
            for (int id : loop) { const XMFLOAT3& p = outline.points[id]; lp.pts.push_back(XMFLOAT2(Dot(p, u), Dot(p, v))); }
            loops.push_back(std::move(lp));
        }
        for (const CapPoly& cap : BuildCapPolys(loops))   // outer boundaries with their holes bridged in
        {
            const std::vector<int>& loop = cap.ids;
            const std::vector<XMFLOAT2>& poly = cap.pts;
            XMFLOAT2 mid(0.0f, 0.0f);   // the cap's centre: its uv is measured from here
            for (const XMFLOAT2& q : poly) { mid.x += q.x; mid.y += q.y; }
            mid.x /= (float)poly.size(); mid.y /= (float)poly.size();
            std::vector<int> tris;
            EarClip(poly, tris);
            for (size_t t = 0; t + 2 < tris.size(); t += 3)
            {
                Vertex c[3];
                for (int k = 0; k < 3; ++k)
                {
                    c[k].pos = outline.points[loop[tris[t + k]]];
                    // planar position on the cut face (m) from the loop's centre. 2026-10-29 F5: measured from the
                    // origin instead, a cut 1.4 m up was shifted far across the atlas and part of it sampled black.
                    const XMFLOAT2 q(poly[tris[t + k]].x - mid.x, poly[tris[t + k]].y - mid.y);
                    c[k].uv  = XMFLOAT2(capUv.center.x + q.x * capUv.scale, capUv.center.y + q.y * capUv.scale);
                }
                // back side: cap faces +n (toward the front side); front side: cap faces -n.
                // A CCW triangle faces +n geometrically; flip it when the mesh's winding
                // convention is the opposite one.
                const XMFLOAT3 lift(n.x * capUv.lift, n.y * capUv.lift, n.z * capUv.lift);   // 0 unless a worn part (CapUv::lift)
                Vertex b[3] = { c[0], c[1], c[2] };
                for (int k = 0; k < 3; ++k) { b[k].normal = n; b[k].pos = XMFLOAT3(c[k].pos.x + lift.x, c[k].pos.y + lift.y, c[k].pos.z + lift.z); }
                if (winding > 0) AddTri(back, b[0], b[1], b[2]); else AddTri(back, b[0], b[2], b[1]);
                for (int k = 0; k < 3; ++k) { c[k].normal = negN; c[k].pos = XMFLOAT3(c[k].pos.x - lift.x, c[k].pos.y - lift.y, c[k].pos.z - lift.z); }
                if (winding > 0) AddTri(front, c[0], c[2], c[1]); else AddTri(front, c[0], c[1], c[2]);
            }
        }
        return true;
    }
}
