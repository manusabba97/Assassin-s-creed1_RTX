// Standalone C++17 checks. No game files or GPU needed.
#include "../mod/src/occlusion.h"

#include <cassert>
#include <limits>

using namespace ac1rtx::occlusion;

int main() {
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
