// Standalone C++17 tests using the subset of the Remix C API needed by retained.h.
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <vector>
#include <map>

using remixapi_MeshHandle = void*;
struct Transform {
  float matrix[3][4];
};
struct remixapi_InstanceInfo {
  uint32_t sType = 1;
  void* pNext = nullptr;
  uint32_t categoryFlags = 0;
  void* mesh = nullptr;
  Transform transform = {};
  uint32_t doubleSided = 0;
};
using PFN_remixapi_CreateRetainedInstances = int (*)(const remixapi_InstanceInfo*, uint32_t, uint64_t*);
using PFN_remixapi_DestroyRetainedInstances = int (*)(const uint64_t*, uint32_t);
using PFN_remixapi_DrawRetainedInstances = int (*)(const float*);
constexpr int REMIXAPI_ERROR_CODE_SUCCESS = 0;
#include "../mod/src/retained.h"
using ac1rtx::remix::RetainedPlacements;
std::map<uint64_t, remixapi_InstanceInfo> live;
unsigned adds = 0, dels = 0, numDraw = 0, directCalls = 0, nextHandle = 0;
static bool failCreate, failReplay, failDelete;
std::vector<uint64_t> removals;
int create(const remixapi_InstanceInfo* d, uint32_t n, uint64_t* out) {
  if (failCreate) return -1;
  for (uint32_t i = 0; i < n; ++i) {
    out[i] = ++nextHandle;
    live[out[i]] = d[i];
  }
  ++adds;
  return 0;
}
int del(const uint64_t* hs, uint32_t n) {
  if (failDelete) {
    failDelete = false;
    return -1;
  }
  for (uint32_t i = 0; i < n; ++i)
    removals.push_back(hs[i]);
  ++dels;
  return 0;
}
int replay(const float* origin) {
  assert(!origin);
  for (auto id : removals)
    assert(live.erase(id) == 1);
  removals.clear();
  if (failReplay) return -1;
  ++numDraw;
  return 0;
}
int send(const remixapi_InstanceInfo*) {
  ++directCalls;
  return 0;
}
auto pos(int k) {
  remixapi_InstanceInfo info;
  info.mesh = reinterpret_cast<void*>(uintptr_t(17 * k + 1));
  info.transform.matrix[0][3] = k;
  return info;
}
int main() {
  RetainedPlacements batch;
  assert(!batch.queue(pos(1)));
  assert(!batch.attach(nullptr, del, replay));
  assert(!batch.attach(create, nullptr, replay));
  assert(!batch.attach(create, del, nullptr));
  assert(batch.attach(create, del, replay));
  auto item = pos(0);
  item.pNext = &item;
  assert(!batch.queue(item));
  item.pNext = nullptr;
  item.categoryFlags = 1;
  assert(!batch.queue(item));
  item.categoryFlags = 0;
  item.mesh = nullptr;
  assert(!batch.queue(item));
  assert(batch.finish(send) && numDraw == 0);
  for (int k = 0; k < 4096; k++)
    assert(batch.queue(pos(k)));
  assert(batch.finish(send) && live.size() == 4096 && numDraw == 1 && adds == 1 && dels == 0);
  for (int k = 4095; k >= 0; k--)
    assert(batch.queue(pos(k)));
  assert(!batch.queue(pos(2)));
  assert(batch.finish(send) && live.size() == 4096 && numDraw == 2 && adds == 1 && dels == 0);
  item = pos(1);
  assert(batch.queue(item));
  item.transform.matrix[0][0] = 1;
  assert(batch.queue(item));
  item.doubleSided = 1;
  assert(batch.queue(item));
  assert(batch.finish(send) && live.size() == 3 && adds == 2 && dels == 1);
  assert(batch.finish(send) && live.empty() && dels == 2 && numDraw == 4);
  assert(batch.queue(pos(1)) && batch.finish(send));
  failCreate = true;
  assert(batch.queue(pos(1)) && batch.queue(pos(2)) && !batch.finish(send));
  assert(live.empty() && directCalls == 2 && !batch.queue(pos(1)));
  failCreate = false;
  failReplay = true;
  assert(batch.attach(create, del, replay) && batch.queue(pos(0)) && !batch.finish(send));
  assert(live.empty() && directCalls == 3 && !batch.queue(pos(1)));
  failReplay = false;
  assert(batch.attach(create, del, replay) && batch.queue(pos(0)) && batch.queue(pos(1)) && batch.finish(send));
  failDelete = true;
  assert(batch.queue(pos(1)) && !batch.finish(send));
  assert(live.empty() && directCalls == 4 && !batch.queue(pos(0)));
}
