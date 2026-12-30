#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ac1rtx::occlusion {

struct Bounds {
  float lo[3] = {1e30f, 1e30f, 1e30f};
  float hi[3] = {-1e30f, -1e30f, -1e30f};
  bool valid = true;

  // Enclose a box after an arbitrary affine transform (3 rows, 4 columns).
  void include(const float* center, const float* half, const float* transform) {
    for (int i = 0; i < 3; ++i) {
      const auto* r = transform + i * 4;
      const float c = center[0] * r[0] + center[1] * r[1] + center[2] * r[2] + r[3];
      const float h = half[0] * std::abs(r[0]) + half[1] * std::abs(r[1]) + half[2] * std::abs(r[2]);
      if (!(std::isfinite(c) && std::isfinite(h))) {
        valid = false;
        return;
      }
      lo[i] = std::min(lo[i], c - h);
      hi[i] = std::max(hi[i], c + h);
    }
  }
};

struct Point {
  float x, y, w;
};

struct Transform {
  float m[3][4];

  Point project(const float* point) const {
    auto dot = [point](const float* r) { return point[0] * r[0] + point[1] * r[1] + point[2] * r[2] + r[3]; };
    return {dot(m[0]), dot(m[1]), dot(m[2])};
  }

  Transform combine(const float world[3][4]) const {
    Transform out;
    for (int i = 0; i < 3; ++i) {
      for (int j = 0; j < 4; ++j) {
        out.m[i][j] = m[i][0] * world[0][j] + m[i][1] * world[1][j] + m[i][2] * world[2][j];
      }
      out.m[i][3] += m[i][3];
    }
    return out;
  }

  void box(const float* lo, const float* hi, float pad, Point& center, float extent[3]) const {
    float mid[3], half[3];
    for (int i = 0; i < 3; ++i) {
      mid[i] = (lo[i] + hi[i]) * 0.5f;
      half[i] = (hi[i] - lo[i]) * 0.5f + pad;
    }
    center = project(mid);
    for (int i = 0; i < 3; ++i) {
      extent[i] = std::abs(m[i][0]) * half[0] + std::abs(m[i][1]) * half[1] + std::abs(m[i][2]) * half[2];
    }
  }
};

// Prefer keeping a draw to losing a visible part. Clipped triangles, small
// occluders and uncertain depths are skipped. Keep an overscan band at the viewport edge.
class Occluders {
  // A fixed screen coordinate system keeps padding independent of output
  // resolution. Coverage is continuous (no point samples or depth readbacks).
  static constexpr int kWidth = 256, kHeight = 144;
  static constexpr float kNear = 0.45f, kFar = 48.0f;
  struct Vec {
    double x, y;
  };
  static constexpr int kMaxCorners = 12;
  struct Poly {
    Vec v[kMaxCorners] = {};
    int n = 0;
    bool add(Vec p) {
      if (n == kMaxCorners) return false;
      v[n++] = p;
      return true;
    }
    // Ignore round-off slivers left by clipping shared edges. A unit here
    // spans 15 pixels on a 4K screen, so 1e-10 is a tiny fraction of a pixel.
    bool nonempty() const {
      if (n < 3) return false;
      double area = 0;
      for (int i = 1; i + 1 < n; ++i) {
        area += (v[i].x - v[0].x) * (v[i + 1].y - v[0].y) - (v[i + 1].x - v[0].x) * (v[i].y - v[0].y);
      }
      return std::abs(area) > 1e-10;
    }
  };
  struct Face {
    float x0, x1, y0, y1, farZ;
    Vec v[3];
    float area;

    // Minimise the edge function over the rectangle. Every point lies
    // inside if even the minimum is nonnegative on all three edges.
    bool contains(float left, float right, float top, float bottom) const {
      if (x0 > left || x1 < right || y0 > top || y1 < bottom) return false;
      for (int i = 0; i < 3; ++i) {
        const auto& a = v[i];
        const auto& b = v[(i + 1) % 3];
        const double dx = b.x - a.x, dy = b.y - a.y;
        const double x = dy < 0 ? right : left, y = dx > 0 ? bottom : top;
        if ((x - a.x) * dy - (y - a.y) * dx < 0) return false;
      }
      return true;
    }
  };
  std::vector<Face> faces;
  static constexpr int kRows = 12;
  std::vector<unsigned> rows[kRows];
  static int row(float y) { return int(std::clamp(y, 0.0f, float(kHeight - 1))) / (kHeight / kRows); }
  float xScale = 0, yScale = 0;
  Transform camera = {};

  // One bit per 8x12 tile, with conservative four-metre depth slices.
  // Empty tiles can never contribute to a character occlusion proof.
  static constexpr int kSlices = 16;
  bool filter = false;
  uint32_t wanted[kSlices][kRows] = {};
  static int slice(float d) { return int(std::clamp(d, 0.f, 63.f)) / 4; }
  static uint32_t mask(float left, float right) {
    unsigned l = unsigned(std::clamp(left, 0.f, float(kWidth - 1))) / 8;
    unsigned r = unsigned(std::clamp(right, 0.f, float(kWidth - 1))) / 8;
    return (0xffffffffu << l) & (0xffffffffu >> (31u - r));
  }
  bool needed(float x0, float x1, float y0, float y1, float z) const {
    if (!filter) return true;
    if (!(std::isfinite(x0) && std::isfinite(x1) && std::isfinite(y0) && std::isfinite(y1) && std::isfinite(z)))
      return true;
    uint32_t bits = mask(x0, x1);
    const auto& layer = wanted[slice(z)];
    for (int j = row(y0); j <= row(y1); ++j)
      if (layer[j] & bits) return true;
    return false;
  }
  bool projectActor(const Bounds& bounds, float& nearZ, float& left, float& right, float& top, float& bottom) const {
    if (!bounds.valid) return false;
    for (int i = 0; i < 3; ++i) {
      if (!(bounds.lo[i] <= bounds.hi[i] && std::isfinite(bounds.lo[i]) && std::isfinite(bounds.hi[i]))) return false;
    }
    Point c;
    float ext[3];
    camera.box(bounds.lo, bounds.hi, 0.27f, c, ext);
    nearZ = c.w - ext[2];
    const float farZ = c.w + ext[2];
    if (!(nearZ >= 12 && farZ <= 200)) return false;
    // Divide the extremes by the depth that expands the projected box.
    auto low = [&](float x) { return x / (x < 0 ? nearZ : farZ); };
    auto high = [&](float x) { return x / (x > 0 ? nearZ : farZ); };
    left = low(c.x - ext[0]) * xScale + kWidth / 2 - 2;
    right = high(c.x + ext[0]) * xScale + kWidth / 2 + 2;
    top = low(c.y - ext[1]) * yScale + kHeight / 2 - 2;
    bottom = high(c.y + ext[1]) * yScale + kHeight / 2 + 2;
    if (!(std::isfinite(left) && std::isfinite(top) && std::isfinite(right) && std::isfinite(bottom))) return false;
    if (!(left < kWidth && right >= 0 && top < kHeight && bottom >= 0 && left < right && top < bottom)) return false;
    // Keep an extra band on each side of the image. Still require geometry
    // covering every point of the projected visible box, including this band.
    left = std::max(-2.0f, left);
    right = std::min(kWidth + 2.0f, right);
    top = std::max(-2.0f, top);
    bottom = std::min(kHeight + 2.0f, bottom);
    return true;
  }

 public:
  // Optional broad phase. Mark all current bounds before adding any
  // geometry. A caller not using it still sees all potential occluders.
  void markActor(const Bounds& bounds) {
    filter = true;
    float depth, x0, x1, y0, y1;
    if (!projectActor(bounds, depth, x0, x1, y0, y1)) return;
    const auto bits = mask(x0, x1);
    for (int i = 0; i <= slice(depth - 2.f); ++i)
      for (int j = row(y0); j <= row(y1); ++j)
        wanted[i][j] |= bits;
  }
  bool begin(const float* view, const float* projection) {
    filter = false;
    faces.clear();
    for (auto& layer : wanted)
      std::fill_n(layer, kRows, 0u);
    for (auto& r : rows)
      r.clear();
    for (int i = 0; i < 16; ++i) {
      if (!std::isfinite(view[i]) || !std::isfinite(projection[i])) return false;
    }
    // Only the game's symmetric perspective camera is supported.
    if (projection[0] <= 0 || projection[5] <= 0 || std::abs(projection[11]) != 1.0f) return false;
    for (int i : {1, 3, 4, 7, 8, 9, 12, 13, 15}) {
      if (projection[i] != 0.0f) return false;
    }
    xScale = projection[0] * (kWidth / 2);
    yScale = projection[5] * (kHeight / 2);
    for (int i = 0; i < 4; ++i) {
      camera.m[0][i] = view[i * 4];
      camera.m[1][i] = view[i * 4 + 1];
      camera.m[2][i] = view[i * 4 + 2] * projection[11];
    }
    return true;
  }

  Transform localToView(const float world[3][4]) const { return camera.combine(world); }

  bool outside(const Transform& transform, const float* lo, const float* hi) const {
    Point c;
    float ext[3];
    transform.box(lo, hi, 0, c, ext);
    const float farZ = c.w + ext[2];
    const float nearZ = c.w - ext[2];
    if (nearZ > kFar || farZ < kNear || (std::abs(c.x) - ext[0]) * xScale > farZ * (kWidth / 2) ||
        (std::abs(c.y) - ext[1]) * yScale > farZ * (kHeight / 2))
      return true;
    if (!(nearZ >= kNear && farZ >= nearZ && std::isfinite(c.x) && std::isfinite(c.y))) return false;
    auto low = [&](float x) { return x / (x < 0 ? nearZ : farZ); };
    auto high = [&](float x) { return x / (x > 0 ? nearZ : farZ); };
    return !needed(low(c.x - ext[0]) * xScale + kWidth / 2 - .01f, high(c.x + ext[0]) * xScale + kWidth / 2 + .01f,
                   low(c.y - ext[1]) * yScale + kHeight / 2 - .01f, high(c.y + ext[1]) * yScale + kHeight / 2 + .01f,
                   nearZ - .01f);
  }

  // Squared length of the cross product = four times the squared area.
  // Cache only large occluders when a mesh is decoded.
  static bool largeEnough(const float* a, const float* b, const float* c) {
    const float u = b[0] - a[0], v = b[1] - a[1], w = b[2] - a[2];
    const float x = c[0] - a[0], y = c[1] - a[1], z = c[2] - a[2];
    const float nx = v * z - w * y, ny = w * x - u * z, nz = u * y - v * x;
    return nx * nx + ny * ny + nz * nz > 0.80f;
  }

  void addTriangle(Point a, Point b, Point c, bool doubleSided) {
    auto project = [&](Point& p) {
      if (!(p.w >= kNear && p.w <= kFar)) return false;
      p.x = p.x * (xScale / p.w) + kWidth / 2;
      p.y = p.y * (yScale / p.w) + kHeight / 2;
      return std::abs(p.x) < 1e5f && std::abs(p.y) < 1e5f;
    };
    if (!project(a) || !project(b) || !project(c)) return;
    const float x0 = std::min({a.x, b.x, c.x}), x1 = std::max({a.x, b.x, c.x});
    const float y0 = std::min({a.y, b.y, c.y}), y1 = std::max({a.y, b.y, c.y});
    if (x0 > kWidth || x1 < 0 || y0 > kHeight || y1 < 0) return;
    if (!needed(x0, x1, y0, y1, std::max({a.w, b.w, c.w}))) return;
    // The static mesh decoder has already converted the winding to D3DCULL_CCW.
    const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (std::abs(area) < 0.05f || (!doubleSided && area > 0)) return;
    if (area > 0) std::swap(b, c);
    for (int j = row(y0); j <= row(y1); ++j)
      rows[j].push_back(unsigned(faces.size()));
    faces.push_back({x0, x1, y0, y1, std::max({a.w, b.w, c.w}), {{a.x, a.y}, {b.x, b.y}, {c.x, c.y}}, std::abs(area)});
  }

 private:
  // Clip a convex polygon by the three half-planes of each triangle. Queue
  // the outside pieces for the remaining faces. Stop as soon as a piece is
  // visible or either budget is exhausted. No recursion on the render thread.
  static bool contains(const Poly& box, const Face* const* candidates, int count) {
    struct Piece {
      Poly polygon;
      int next;
    };
    Piece pieces[32];
    int pending = 0;
    pieces[pending++] = {box, 0};
    int budget = 96;
    while (pending) {
      auto [p, first] = pieces[--pending];
      bool pieceCovered = false;
      for (int i = first; i < count; ++i) {
        const auto& face = *candidates[i];
        bool missed = false;
        for (int edge = 0; edge < 3; ++edge) {
          const auto a = face.v[edge], b = face.v[(edge + 1) % 3];
          bool all = true, none = true;
          double distance[kMaxCorners];
          for (int j = 0; j < p.n; ++j) {
            distance[j] = (p.v[j].x - a.x) * (b.y - a.y) - (p.v[j].y - a.y) * (b.x - a.x);
            none = none && distance[j] <= 0;
            all = all && distance[j] >= 0;
          }
          if (all) continue;
          if (none) {
            missed = true;
            break;
          }
          Poly in, out;
          Vec u = p.v[p.n - 1];
          double d = distance[p.n - 1];
          for (int j = 0; j < p.n; ++j) {
            const Vec v = p.v[j];
            const double e = distance[j];
            if ((d > 0 && e < 0) || (d < 0 && e > 0)) {
              const double t = d / (d - e);
              const Vec hit{u.x + (v.x - u.x) * t, u.y + (v.y - u.y) * t};
              if (!in.add(hit) || !out.add(hit)) return false;
            }
            if (e >= 0 && !in.add(v)) return false;
            if (e <= 0 && !out.add(v)) return false;
            u = v;
            d = e;
          }
          if (out.nonempty()) {
            if (pending == 32 || --budget < 0) return false;
            pieces[pending++] = {out, i + 1};
          }
          if (!in.nonempty()) break;
          p = in;
        }
        if (!missed) {
          pieceCovered = true;
          break;
        }
      }
      if (!pieceCovered) return false;
    }
    return true;
  }

 public:
  bool covered(const Bounds& bounds) const {
    float nearZ, left, right, top, bottom;
    if (!projectActor(bounds, nearZ, left, right, top, bottom)) return false;
    Poly box = {{{left, top}, {right, top}, {right, bottom}, {left, bottom}}, 4};
    // Each face must be at least two metres in front of the entire box.
    const Face* candidates[512];
    int count = 0;
    const int first = row(top), last = row(bottom);
    for (int j = first; j <= last && count < 512; ++j) {
      for (unsigned index : rows[j]) {
        const auto& face = faces[index];
        if (j != first && row(face.y0) != j) continue;
        if (face.farZ >= nearZ - 2.0f || face.x0 > right || face.x1 < left || face.y0 > bottom || face.y1 < top)
          continue;
        if (face.contains(left, right, top, bottom)) return true;
        candidates[count++] = &face;
        if (count == 512) break;
      }
    }
    if (count < 2) return false; // already checked each face on its own
    // Cover large spans first to avoid fragmenting the box.
    std::sort(candidates, candidates + count, [](auto a, auto b) { return a->area > b->area; });
    return contains(box, candidates, count);
  }
};

} // namespace ac1rtx::occlusion
