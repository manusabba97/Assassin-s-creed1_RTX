#pragma once

#include "skinned.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace ac1rtx::skinned {

// A Remix mesh can have several materials, but its instances share one
// double-sided flag and each vertex stores byte-sized palette indices.
constexpr uint32_t kPaletteLimit = 256;
struct Batch {
  std::vector<const Draw*> parts;
  uint32_t bones = 0;
};

// Keep the scratch storage, never the draws. Input is the colour pass from
// just one frame. A missing placement, an unsupported palette or a single
// surface still follows the original DrawInstance path.
class Batcher {
  std::vector<Batch> batches;

 public:
  template <class Hidden, class Single, class Submit>
  void run(const std::vector<Draw>& draws, const Hidden& hidden, Single single, Submit submit,
           bool prepareHidden = false) {
    std::unordered_map<const void*, size_t> groups[2];
    size_t used = 0;
    for (const auto& draw : draws) {
      const bool skip = !hidden.empty() && hidden.count(draw.placement);
      if (skip && !prepareHidden) continue;
      const auto size = draw.bones.size();
      if (!draw.placement || !size || size % 12 || size > 12u * kPaletteLimit) {
        if (!skip) single(draw);
        continue;
      }
      const auto bones = static_cast<uint32_t>(size / 12);
      auto [it, first] = groups[draw.cull == 1].try_emplace(draw.placement, used);
      if (first || batches[it->second].bones + bones > kPaletteLimit) {
        it->second = used++;
        if (used > batches.size()) batches.emplace_back();
      }
      auto& batch = batches[it->second];
      batch.bones += bones;
      batch.parts.push_back(&draw);
    }
    for (size_t i = 0; i < used; ++i) {
      auto& batch = batches[i];
      if (batch.parts.size() > 1) {
        // The game can reorder opaque ranges between frames. Keep the same
        // surface order for both the mesh cache and its concatenated palette.
        std::sort(batch.parts.begin(), batch.parts.end(), [](const Draw* a, const Draw* b) {
          const auto key = [](const Draw* d) {
            return std::make_tuple(d->meshKey, d->range, d->cull, reinterpret_cast<uintptr_t>(d->matInst));
          };
          return key(a) < key(b);
        });
      }
      const bool invisible = prepareHidden && !hidden.empty() && hidden.count(batch.parts.front()->placement);
      const bool submitted = batch.parts.size() > 1 && submit(batch, invisible);
      if (!invisible && !submitted) {
        for (const auto* draw : batch.parts)
          single(*draw);
      }
      batch.parts.clear();
      batch.bones = 0;
    }
  }
};

// Bound movement over the complete bind-pose box of each influencing bone.
// A weighted average with normalised, nonnegative weights cannot move farther
// than the largest of these bounds. Also reject large rotations in small bones.
template <class Matrix>
bool withinTolerance(const std::vector<BoneBounds>& bounds, const std::vector<Matrix>& previous,
                     const std::vector<Matrix>& next, float tolerance) {
  if (previous.size() != next.size() || bounds.empty() || !std::isfinite(tolerance) || tolerance <= 0) return false;
  const float squared = tolerance * tolerance;
  for (const auto& box : bounds) {
    if (box.bone >= previous.size()) return false;
    float distance2 = 0;
    for (int i = 0; i < 3; ++i) {
      const auto* p = previous[box.bone].matrix[i];
      const auto* n = next[box.bone].matrix[i];
      const float x = n[0] - p[0], y = n[1] - p[1], z = n[2] - p[2];
      if (!(x * x + y * y + z * z <= 0.0012f)) return false;
      const float delta = std::abs(x * box.center[0] + y * box.center[1] + z * box.center[2] + (n[3] - p[3])) +
                          std::abs(x) * box.halfSize[0] + std::abs(y) * box.halfSize[1] + std::abs(z) * box.halfSize[2];
      distance2 += delta * delta;
    }
    if (!(distance2 <= squared)) return false;
  }
  return true;
}

// The opaque identifier is only a lookup hint. Never dereference it. Always
// compare to the last submitted pose, so per-frame error cannot accumulate.
template <class Matrix> struct Pose {
  uint64_t seen = 0, sampled = 0;
  std::vector<Matrix> bones;

  const Matrix* select(uint64_t frame, uintptr_t id, const std::vector<BoneBounds>& bounds,
                       const std::vector<Matrix>& current, float tolerance) {
    // Stagger refreshes across actors. Neither a gap, e.g. after culling,
    // nor a changed palette layout can reuse the previous pose.
    const auto lifetime = 5u + ((id >> 5) & 3u);
    const bool reuse =
        seen + 1 == frame && frame - sampled < lifetime && withinTolerance(bounds, bones, current, tolerance);
    seen = frame;
    if (!reuse) {
      bones = current;
      sampled = frame;
    }
    return bones.data();
  }
};
} // namespace ac1rtx::skinned
