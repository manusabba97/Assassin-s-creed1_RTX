// Standalone C++17 checks. No game files or GPU needed.
#include "../mod/src/occlusion.h"

#include <array>
#include <cassert>
#include <random>
#include <limits>

using namespace ac1rtx::occlusion;

// Compare the tile filter with scanning all triangles. Both paths use
// exactly the same camera and actor bounds, including on a camera cut.
static void compareFilteredScene() {
  const float view[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
  const float proj[16] = { 1.2f, 0, 0, 0, 0, 2.1f, 0, 0, 0, 0, 1, 1, 0, 0, -.1f, 0 };
  const float world[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
  std::mt19937 engine(6719);
  std::uniform_real_distribution<float> sample(-1, 1);
  Occluders all, filtered;
  unsigned hidden = 0;
  for (int frame = 0; frame < 256; ++frame) {
    assert(all.begin(view, proj) && filtered.begin(view, proj));
    const auto transform = filtered.localToView(world);
    std::array<Bounds, 64> actors;
    for (auto& actor : actors) {
      const float z = 49 + 47 * sample(engine);
      const float pos[] = { z * sample(engine), 0.6f * z * sample(engine), z };
      for (int i = 0; i < 3; ++i) {
        actor.lo[i] = pos[i] - (i == 2 ? 1.f : .45f);
        actor.hi[i] = pos[i] + (i == 2 ? 1.f : .45f);
      }
      filtered.markActor(actor);
    }
    const int count = frame % 7 == 0 ? 0 : 600;
    for (int i = 0; i < count; ++i) {
      const float z = 32 + 31 * sample(engine), x = z * sample(engine), y = z * sample(engine) * .6f;
      const float w = 4 + 3.99f * sample(engine), h = 1.5f + 1.49f * sample(engine);
      const float lo[] = { x - w, y - h, z }, hi[] = { x + w, y + h, z };
      const Point a = { x - w, y - h, z }, b = { x + w, y - h, z }, c = { x + w, y + h, z };
      all.addTriangle(a, b, c, true);
      if (!filtered.outside(transform, lo, hi)) filtered.addTriangle(a, b, c, true);
    }
    for (const auto& actor : actors) {
      const bool expected = all.covered(actor);
      assert(filtered.covered(actor) == expected);
      hidden += expected;
    }
  }
  assert(hidden > 0 && hidden < 256 * 64);
}

int main() {
  compareFilteredScene();
  const float view[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
  float projection[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, -1, 0 };
  const float world[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 5 } };
  const float origin[3] = {};
  const float center[3] = { 0, 0, 20 };
  const float half[3] = { 0.25f, 0.5f, 1 };
  const float pose[12] = { 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0 };
  Bounds box;
  box.include(center, half, pose);
  assert(box.lo[0] == -0.5f && box.hi[1] == 0.25f && box.hi[2] == 21);
  Occluders buffer;
  assert(!buffer.begin(view, view));
  projection[8] = 0.1f;
  assert(!buffer.begin(view, projection));
  projection[8] = 0;
  assert(buffer.begin(view, projection));
  assert(buffer.localToView(world).project(origin).w == 5);
  assert(!buffer.covered(box));

  const Point a = { -9, -8, 8 }, b = { 0, 9, 8 }, c = { 9, -8, 8 };
  buffer.addTriangle(a, c, b, false);
  assert(!buffer.covered(box));  // back face
  buffer.addTriangle(a, b, { 9, -8, 19 }, false);
  assert(!buffer.covered(box));  // one corner too far away
  buffer.addTriangle(a, b, { 9, -8, 0.01f }, false);
  assert(!buffer.covered(box));  // crosses the near plane
  buffer.addTriangle(a, b, c, false);
  assert(buffer.covered(box));
  auto player = box;
  player.lo[2] = 10;
  assert(!buffer.covered(player));  // nearby character
  auto outside = box;
  outside.hi[0] = 22;
  assert(!buffer.covered(outside));  // off-screen shadow caster
  auto visible = box;
  const float hand[3] = { 0, 10, 20 };
  visible.include(hand, half, pose);
  assert(!buffer.covered(visible));  // another range of the same placement
  auto bad = box;
  bad.valid = false;
  assert(!buffer.covered(bad));
  const float nan[3] = { std::numeric_limits<float>::quiet_NaN(), 0, 0 };
  box.include(nan, half, pose);
  assert(!buffer.covered(box));

  assert(buffer.begin(view, projection));
  assert(!buffer.covered(player));
  box = {};
  box.include(center, half, pose);
  assert(!buffer.covered(box));  // previous camera cleared
  buffer.addTriangle({ -8, 0, 8 }, { -0.01f, 8, 8 }, { -0.01f, -8, 8 }, true);
  buffer.addTriangle({ 8, 0, 8 }, { 0.01f, 8, 8 }, { 0.01f, -8, 8 }, true);
  assert(!buffer.covered(box));  // narrow slit even though both sides are covered
  buffer.addTriangle(a, c, b, true);
  assert(buffer.covered(box));

  // Two triangles sharing a diagonal form one opaque wall. Losing one
  // triangle (or placing it behind the character) must keep the placement.
  assert(buffer.begin(view, projection));
  buffer.addTriangle({ -6, -6, 8 }, { -6, 6, 8 }, { 6, 6, 8 }, false);
  assert(!buffer.covered(box));
  buffer.addTriangle({ -6, -6, 8 }, { 6, 6, 8 }, { 6, -6, 23 }, false);
  assert(!buffer.covered(box));
  buffer.addTriangle({ -6, -6, 8 }, { 6, 6, 8 }, { 6, -6, 8 }, false);
  assert(buffer.covered(box));

  // Mark the actor before adding faces, as the real scene does. Reject
  // tiles at the edge and behind the actor without losing the wall.
  assert(buffer.begin(view, projection));
  buffer.markActor(box);
  auto transform = buffer.localToView(world);
  const float edge[3] = { 4, 0, 0 };
  const float distant[3] = { 0, 0, 30 };
  assert(buffer.outside(transform, edge, edge));
  assert(buffer.outside(transform, distant, distant));
  assert(!buffer.outside(transform, origin, origin));
  buffer.addTriangle(a, b, c, false);
  assert(buffer.covered(box));
  assert(buffer.begin(view, projection));
  buffer.markActor(bad);
  buffer.addTriangle(a, b, c, false);
  assert(!buffer.covered(box));  // reset also cleared the tile mask
  assert(buffer.begin(view, projection));
  assert(!buffer.outside(transform, edge, edge));  // unfiltered again

  // The actual scene uses a right-handed camera.
  projection[11] = -1;
  assert(buffer.begin(view, projection));
  buffer.addTriangle(a, b, c, false);
  assert(!buffer.covered(box));  // entirely behind the camera
  box.lo[2] = -21;
  box.hi[2] = -19;
  assert(buffer.covered(box));
  projection[0] = std::numeric_limits<float>::quiet_NaN();
  assert(!buffer.begin(view, projection));
  assert(!buffer.covered(box));  // failed setup also clears accumulated faces
}
