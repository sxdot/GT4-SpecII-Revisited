#include "gt4r/formats/course/runway_gtrw.h"

#include <memory>

#include "formats/course/road.h"

#include <algorithm>
#include <cmath>

namespace gt4r::course {

namespace {

struct Box {
    float lo[3], hi[3];
};

// The tree over the triangles: x and z split by turns at the place nearest the middle of the
// triangles' centres, a leaf listing every triangle whose box meets its cell (in x and z).
struct TreeBuilder {
    const Runway& r;
    std::vector<Box> boxes; // per triangle
    std::vector<float> centre[3];
    Bytes nodes;
    std::vector<Runway::Cluster> leaves;

    void build(u32 depth, Box cell, std::vector<u16>&& tris) {
        if (depth == 0) {
            Runway::Cluster c;
            c.triangles = std::move(tris);
            leaves.push_back(std::move(c));
            return;
        }
        const float ex = cell.hi[0] - cell.lo[0], ez = cell.hi[2] - cell.lo[2];
        const int axis = ex >= ez ? 0 : 2;
        const float lo = cell.lo[axis], span = cell.hi[axis] - cell.lo[axis];
        // The middle of the triangles' centres, rounded to the 64 places a node can name.
        std::vector<float> c;
        c.reserve(tris.size());
        for (u16 t : tris) c.push_back(centre[axis][t]);
        float mid = lo + span * 0.5f;
        if (!c.empty()) {
            std::nth_element(c.begin(), c.begin() + ptrdiff_t(c.size() / 2), c.end());
            mid = c[c.size() / 2];
        }
        int place = span > 0 ? int(std::lround((mid - lo) / span * 64.0f - 0.5f)) : 31;
        place = std::clamp(place, 0, 63);
        nodes.push_back(u8((axis == 0 ? 0 : 2) << 6 | place));
        const float split = lo + span * (float(place) + 0.5f) / 64.0f;
        std::vector<u16> left, right;
        for (u16 t : tris) {
            if (boxes[t].lo[axis] < split) left.push_back(t);
            if (boxes[t].hi[axis] >= split) right.push_back(t);
        }
        tris.clear();
        tris.shrink_to_fit();
        Box a = cell, b = cell;
        a.hi[axis] = split, b.lo[axis] = split;
        build(depth - 1, a, std::move(left));  // the left subtree first, as stored
        build(depth - 1, b, std::move(right));
    }
};

} // namespace

void add_road_lookups(Runway& r) {
    r.wall_indices.clear(), r.checkpoint_lookup.clear();
    // Each triangle's walls, as RNW4 keeps them: the triangle's `flags` word is a run of `wall_indices` (bits 0-23 its
    // first, 24-31 its length) naming the wall points whose segment (the point to the next) is near it. The GT4 rules'
    // collision looks for walls only there (sim/collide.cpp Walls::each, from the triangle under the car); without them a
    // car drives through every wall. Near: the segment's span within kReach of the triangle's from above, and within
    // kLevel of its height (a road over or under another keeps its own walls).
    if (!r.triangles.empty() && !r.wall_vertices.empty() && r.wall_vertices.size() <= 0x7FFF) {
        constexpr float kReach = 8.0f, kLevel = 6.0f, kCell = 16.0f;
        struct Seg { u32 first; float x0, z0, x1, z1, y0, y1; };
        std::vector<Seg> segs;
        for (const auto& [a, b] : r.wall_segments()) {
            const Vec3 &p = r.wall_vertices[a].pos, &q = r.wall_vertices[b].pos;
            segs.push_back({a, std::min(p.x, q.x), std::min(p.z, q.z), std::max(p.x, q.x), std::max(p.z, q.z), std::min(p.y, q.y), std::max(p.y, q.y)});
        }
        // The segments on a grid of cells, each in every cell its span (with the reach) meets.
        const float gx = r.min.x - kReach - kCell, gz = r.min.z - kReach - kCell;
        const int nx = int((r.max.x - gx + kReach) / kCell) + 2, nz = int((r.max.z - gz + kReach) / kCell) + 2;
        auto cx = [&](float x) { return std::clamp(int((x - gx) / kCell), 0, nx - 1); };
        auto cz = [&](float z) { return std::clamp(int((z - gz) / kCell), 0, nz - 1); };
        std::vector<std::vector<u32>> grid(size_t(nx) * size_t(nz));
        for (u32 s = 0; s < segs.size(); ++s)
            for (int z = cz(segs[s].z0 - kReach); z <= cz(segs[s].z1 + kReach); ++z)
                for (int x = cx(segs[s].x0 - kReach); x <= cx(segs[s].x1 + kReach); ++x) grid[size_t(z) * size_t(nx) + size_t(x)].push_back(s);
        std::vector<u32> near;
        for (Runway::Triangle& t : r.triangles) {
            const Vec3 &a = r.vertices[t.v[0]].pos, &b = r.vertices[t.v[1]].pos, &c = r.vertices[t.v[2]].pos;
            const float x0 = std::min({a.x, b.x, c.x}), x1 = std::max({a.x, b.x, c.x}), z0 = std::min({a.z, b.z, c.z}), z1 = std::max({a.z, b.z, c.z});
            const float y0 = std::min({a.y, b.y, c.y}), y1 = std::max({a.y, b.y, c.y});
            near.clear();
            for (int z = cz(z0); z <= cz(z1); ++z)
                for (int x = cx(x0); x <= cx(x1); ++x)
                    for (u32 s : grid[size_t(z) * size_t(nx) + size_t(x)]) {
                        const Seg& g = segs[s];
                        if (g.x0 > x1 + kReach || g.x1 < x0 - kReach || g.z0 > z1 + kReach || g.z1 < z0 - kReach) continue;
                        if (g.y0 > y1 + kLevel || g.y1 < y0 - kLevel) continue;
                        near.push_back(g.first);
                    }
            std::sort(near.begin(), near.end());
            near.erase(std::unique(near.begin(), near.end()), near.end());
            if (near.size() > 0xFF) near.resize(0xFF);
            const size_t first = r.wall_indices.size();
            if (first + near.size() > 0xFFFFFF) throw FormatError("GTRW: more wall lookups than a triangle's word names");
            for (u32 i : near) r.wall_indices.push_back(s16(i));
            t.flags = u32(first) | u32(near.size()) << 24;
        }
    }
    // Each cell's checkpoint pairs (pair i: checkpoint i to the next), as RNW4 lists them: the pairs whose span meets the
    // cell's triangles from above, a little room around both. The distance along the course under the GT4 rules looks in
    // these (sim/ground.cpp course_distance); without them a car is 0 m along everywhere.
    if (const size_t n = r.checkpoints.size(); n >= 2 && !r.clusters.empty()) {
        struct Span { float x0, z0, x1, z1; };
        auto grow = [](Span& s, const Vec3& p) { s.x0 = std::min(s.x0, p.x), s.z0 = std::min(s.z0, p.z), s.x1 = std::max(s.x1, p.x), s.z1 = std::max(s.z1, p.z); };
        constexpr float kRoom = 2.0f;
        std::vector<Span> pairs(n);
        for (size_t i = 0; i < n; ++i) {
            const Runway::Checkpoint &a = r.checkpoints[i], &b = r.checkpoints[(i + 1) % n];
            Span s{a.left.x, a.left.z, a.left.x, a.left.z};
            for (const Vec3* p : {&a.right, &b.left, &b.right}) grow(s, *p);
            pairs[i] = s;
        }
        for (Runway::Cluster& c : r.clusters) {
            if (c.triangles.empty()) continue;
            const Vec3& first = r.vertices[r.triangles[c.triangles[0]].v[0]].pos;
            Span box{first.x, first.z, first.x, first.z};
            for (u16 t : c.triangles)
                for (u16 v : r.triangles[t].v) grow(box, r.vertices[v].pos);
            const size_t from = r.checkpoint_lookup.size();
            for (size_t i = 0; i < n; ++i) {
                const Span& s = pairs[i];
                if (s.x0 - kRoom <= box.x1 && box.x0 <= s.x1 + kRoom && s.z0 - kRoom <= box.z1 && box.z0 <= s.z1 + kRoom) r.checkpoint_lookup.push_back(u16(i));
            }
            if (r.checkpoint_lookup.size() > 0xFFFF) throw FormatError("GTRW: more checkpoint lookups than a Runway's cells name");
            c.checkpoint_first = u16(from), c.checkpoint_count = u16(r.checkpoint_lookup.size() - from);
        }
    }
}

Runway runway_from_gtrw(ByteSpan section) {
    if (!is_gtrw(section)) throw FormatError("not a GTRW road");
    auto shared = std::make_shared<const gt3r::course::Road>(gt3r::course::Road::parse(section));
    const gt3r::course::Road& road = *shared;
    Runway r;
    r.gtrw = shared;
    r.version = 9;
    r.flags = road.header_flag;
    r.length = road.length;
    r.goal_v = road.start_distance;
    // The segments' vertices and triangles, one list.
    for (const gt3r::course::RoadSegment& s : road.segments) {
        const size_t base = r.vertices.size();
        if (base + s.vertices.size() > 0x10000) throw FormatError("GTRW: more vertices than a Runway holds");
        for (size_t i = 0; i < s.vertices.size(); ++i) {
            Runway::Vertex v;
            v.pos = {s.vertices[i].x, s.vertices[i].y, s.vertices[i].z};
            const u32 attrs = i < s.vertex_attrs.size() ? s.vertex_attrs[i] : 0xFFFFFFFFu;
            const u32 a = attrs & 0xFFFF, b = attrs >> 16;
            v.a = s16(u16(a));
            v.b = u8((a * 255 + 32767) / 65535);
            v.c = u8((b * 127 + 32767) / 65535);
            r.vertices.push_back(v);
        }
        for (const gt3r::course::RoadTriangle& t : s.triangles) {
            if (t.a >= s.vertices.size() || t.b >= s.vertices.size() || t.c >= s.vertices.size()) throw FormatError("GTRW: triangle vertex out of range");
            Runway::Triangle o;
            o.v = {u16(base + t.a), u16(base + t.b), u16(base + t.c)};
            o.bits = u8(t.material & 0x1F);
            o.kind = u8(t.flags);
            r.triangles.push_back(o);
        }
    }
    if (r.triangles.size() > 0x10000) throw FormatError("GTRW: more triangles than a Runway's clusters name");
    // The bounds.
    if (!r.vertices.empty()) {
        r.min = r.max = r.vertices[0].pos;
        for (const Runway::Vertex& v : r.vertices) {
            r.min.x = std::min(r.min.x, v.pos.x), r.min.y = std::min(r.min.y, v.pos.y), r.min.z = std::min(r.min.z, v.pos.z);
            r.max.x = std::max(r.max.x, v.pos.x), r.max.y = std::max(r.max.y, v.pos.y), r.max.z = std::max(r.max.z, v.pos.z);
        }
    }
    // The lookup tree: about 32 triangles a leaf.
    if (!r.triangles.empty()) {
        TreeBuilder tb{r, {}, {}, {}, {}};
        tb.boxes.resize(r.triangles.size());
        for (auto& c : tb.centre) c.resize(r.triangles.size());
        std::vector<u16> all(r.triangles.size());
        for (size_t i = 0; i < r.triangles.size(); ++i) {
            const Runway::Triangle& t = r.triangles[i];
            Box b{{1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}};
            for (u16 k : t.v) {
                const float p[3] = {r.vertices[k].pos.x, r.vertices[k].pos.y, r.vertices[k].pos.z};
                for (int a = 0; a < 3; ++a) b.lo[a] = std::min(b.lo[a], p[a]), b.hi[a] = std::max(b.hi[a], p[a]);
            }
            tb.boxes[i] = b;
            for (int a = 0; a < 3; ++a) tb.centre[a][i] = (b.lo[a] + b.hi[a]) * 0.5f;
            all[i] = u16(i);
        }
        u32 depth = 1;
        while (depth < 14 && (size_t(32) << depth) < r.triangles.size()) ++depth;
        r.tree_depth = depth;
        tb.build(depth, Box{{r.min.x, r.min.y, r.min.z}, {r.max.x, r.max.y, r.max.z}}, std::move(all));
        r.tree = std::move(tb.nodes);
        r.clusters = std::move(tb.leaves);
    }
    // The checkpoints: (x0, z0) to (x1, z1) across the course, the direction against the travel.
    auto height = [&](float x, float z) {
        float y = 0;
        return r.height_at(x, z, 1e30f, y) ? y : 0.0f;
    };
    for (const gt3r::course::Checkpoint& c : road.checkpoints) {
        Vec3 p0{c.x0, 0, c.z0}, p1{c.x1, 0, c.z1};
        // Right less left is (dir_z, -dir_x) when the travel is -dir.
        if ((p1.x - p0.x) * c.dir_z - (p1.z - p0.z) * c.dir_x < 0) std::swap(p0, p1);
        Runway::Checkpoint k;
        k.left = p0, k.right = p1;
        k.middle = {(p0.x + p1.x) * 0.5f, 0, (p0.z + p1.z) * 0.5f};
        k.middle.y = height(k.middle.x, k.middle.z);
        k.left.y = k.right.y = k.middle.y;
        k.v = c.distance;
        r.checkpoints.push_back(k);
    }
    // The start grid: Gran Turismo 3's yaw faces (-sin(yaw + pi), -cos(yaw + pi)) = (sin yaw, cos yaw).
    for (const gt3r::course::GridSlot& g : road.grid) r.grid.push_back({{g.pos.x, g.pos.y, g.pos.z}, g.yaw});
    for (const gt3r::course::WallPoint& w : road.wall_points) r.wall_vertices.push_back({{w.pos.x, w.pos.y, w.pos.z}, w.tag});
    add_road_lookups(r);
    r.index_triangles();
    return r;
}

std::optional<Runway> course_road(const CourseFile& file, ByteSpan data) {
    const ByteSpan rnw = file.section(data, kSlotRunway);
    if (Runway::is_runway(rnw)) return Runway::parse(rnw);
    const ByteSpan gtrw = file.section(data, kSlotRoadGtrw);
    if (is_gtrw(gtrw)) return runway_from_gtrw(gtrw);
    return std::nullopt;
}

} // namespace gt4r::course
