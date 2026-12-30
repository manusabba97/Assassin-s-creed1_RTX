// Standalone C++17 tests. No game, SDK or GPU required.
#include "../mod/src/skinned_batch.h"
#include <cassert>
#include <limits>
#include <unordered_set>

using namespace ac1rtx::skinned;

namespace {
struct Matrix {
  float matrix[3][4] = {};
};
Draw part(const void* owner, uint8_t cull, uint32_t range, size_t count) {
  Draw d;
  d.placement = owner;
  d.cull = cull;
  d.range = range;
  d.bones.resize(count * 12);
  return d;
}
} // namespace

int main() {
  Batcher batcher;
  int a = 0, b = 0;
  std::unordered_set<const void*> hidden;
  std::vector<Draw> draws = {part(&a, 2, 4, 1), part(&b, 1, 0, 1),      part(&a, 2, 0, 255), part(&a, 2, 7, 1),
                             part(&a, 1, 2, 2), part(nullptr, 2, 0, 1), part(&b, 1, 1, 3)};
  unsigned direct = 0, grouped = 0;
  bool reject = false;
  auto single = [&](const Draw&) { ++direct; };
  unsigned preloaded = 0;
  auto send = [&](const Batch& batch, bool invisible) {
    if (invisible) {
      ++preloaded;
      assert(batch.parts.front()->placement == &b);
      return false; // A failed preload must never draw a hidden actor.
    }
    ++grouped;
    assert(batch.parts.size() == 2);
    assert(batch.parts[0]->range == 0);
    assert(batch.parts[0]->placement == batch.parts[1]->placement);
    assert(batch.parts[0]->cull == batch.parts[1]->cull);
    assert(batch.bones == (batch.parts[0]->placement == &a ? 256u : 4u));
    return !reject;
  };
  batcher.run(draws, hidden, single, send);
  assert(direct == 3 && grouped == 2);
  // A group of 256 indices must split before a new range is added.
  // Culling is per placement. An unavailable mesh falls back to one draw per range.
  hidden.insert(&b);
  direct = grouped = 0;
  reject = true;
  batcher.run(draws, hidden, single, send);
  assert(direct == 5 && grouped == 1 && preloaded == 0);
  direct = grouped = 0;
  batcher.run(draws, hidden, single, send, true);
  assert(direct == 5 && grouped == 1 && preloaded == 1);
  direct = grouped = 0;
  draws.clear();
  batcher.run(draws, hidden, single, send);
  assert(!direct && !grouped);
  draws = {part(&a, 1, 0, 0), part(&a, 1, 1, 257), part(&a, 1, 2, 2)};
  draws.back().bones.pop_back();
  batcher.run(draws, hidden, single, send);
  assert(direct == 3 && !grouped);

  Pose<Matrix> history;
  std::vector<Matrix> pose(1);
  std::vector<BoneBounds> bounds = {{{0, 0, 0}, {1, 1, 1}, 0}};
  auto select = [&](uint64_t frame) { return history.select(frame, 0, bounds, pose, 0.01f)[0].matrix[0][3]; };
  assert(select(1) == 0);
  pose[0].matrix[0][3] = 0.006f;
  assert(select(2) == 0);
  // Compare to the last submitted transform, not the last input.
  pose[0].matrix[0][3] = 0.012f;
  assert(select(3) == 0.012f);
  pose[0].matrix[0][3] = 0.015f;
  assert(select(5) == 0.015f); // missing frame
  pose[0].matrix[0][3] = 0.016f;
  for (int i = 6; i < 10; ++i)
    assert(select(i) == 0.015f);
  assert(select(10) == 0.016f); // capped lifetime
  pose[0].matrix[1][1] = 0.2f;
  assert(!withinTolerance(bounds, history.bones, pose, 1));
  pose[0].matrix[1][1] = std::numeric_limits<float>::quiet_NaN();
  assert(!withinTolerance(bounds, history.bones, pose, 1));
  pose[0].matrix[1][1] = 0;
  assert(!withinTolerance(bounds, history.bones, pose, 0));
  bounds[0].bone = 1;
  assert(!withinTolerance(bounds, history.bones, pose, 1));
  bounds.clear();
  assert(!withinTolerance(bounds, history.bones, pose, 1));
}
