#pragma once

// Requires the Remix Plus C API. Key plain placements by the fields the host
// submits, never by pointers to the game's temporary instance lists.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace ac1rtx::remix {
class RetainedPlacements {
  struct Key {
    bool operator()(const remixapi_InstanceInfo& a, const remixapi_InstanceInfo& b) const noexcept {
      return a.mesh == b.mesh && a.doubleSided == b.doubleSided &&
             std::memcmp(&a.transform, &b.transform, sizeof(a.transform)) == 0;
    }
  };
  struct Hash {
    size_t operator()(const remixapi_InstanceInfo& draw) const noexcept {
      // Translation distinguishes most repeated placements. Check the full
      // transform in Key so differently rotated objects cannot alias.
      uint32_t hash = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(draw.mesh));
      for (const auto& row : draw.transform.matrix) {
        uint32_t bits;
        std::memcpy(&bits, &row[3], sizeof(bits));
        hash = (hash ^ bits) * 16777619u;
      }
      return hash ^ (hash >> 16);
    }
  };
  struct State {
    uint64_t handle = 0;
    bool visible = false;
  };
  using Table = std::unordered_map<remixapi_InstanceInfo, State, Hash, Key>;
  Table m_entries;
  std::vector<remixapi_InstanceInfo> m_new;
  std::vector<State*> m_slots;
  std::vector<uint64_t> m_handles;
  PFN_remixapi_CreateRetainedInstances m_create = nullptr;
  PFN_remixapi_DestroyRetainedInstances m_destroy = nullptr;
  PFN_remixapi_DrawRetainedInstances m_draw = nullptr;

 public:
  bool attach(PFN_remixapi_CreateRetainedInstances create, PFN_remixapi_DestroyRetainedInstances destroy,
              PFN_remixapi_DrawRetainedInstances draw) {
    if (!create || !destroy || !draw) return false;
    m_create = create;
    m_destroy = destroy;
    m_draw = draw;
    return true;
  }
  bool queue(const remixapi_InstanceInfo& draw) {
    if (!m_draw || !draw.mesh || draw.pNext || draw.categoryFlags) return false;
    auto [it, added] = m_entries.try_emplace(draw);
    State& state = it->second;
    if (state.visible) return false; // Preserve exact duplicates via DrawInstance.
    state.visible = true;
    if (added) {
      m_new.push_back(draw);
      m_slots.push_back(&state); // References to nodes survive a rehash.
    }
    return true;
  }
  template <class Draw> bool finish(Draw direct) {
    if (!m_draw) return true;
    if (m_entries.empty()) return true;
    m_handles.clear();
    for (auto it = m_entries.begin(); it != m_entries.end();) {
      if (!it->second.visible) {
        m_handles.push_back(it->second.handle);
        it = m_entries.erase(it);
      } else {
        it->second.visible = false;
        ++it;
      }
    }
    const bool removed = m_handles.empty() || m_destroy(m_handles.data(), static_cast<uint32_t>(m_handles.size())) ==
                                                  REMIXAPI_ERROR_CODE_SUCCESS;
    bool ok = removed;
    if (ok && !m_new.empty()) {
      m_handles.resize(m_new.size());
      ok = m_create(m_new.data(), static_cast<uint32_t>(m_new.size()), m_handles.data()) == REMIXAPI_ERROR_CODE_SUCCESS;
      if (ok) {
        for (size_t i = 0; i < m_new.size(); ++i)
          m_slots[i]->handle = m_handles[i];
      }
    }
    m_new.clear();
    m_slots.clear();
    // A replay also consumes queued removals. Flush even the last removal
    // before allowing the caller to destroy the mesh it referred to.
    if (ok && m_draw(nullptr) == REMIXAPI_ERROR_CODE_SUCCESS) return true;

    // Creation is all-or-nothing. On failure resubmit every visible item
    // directly and release all registered handles, including failed removals.
    if (removed) m_handles.clear();
    for (const auto& [info, state] : m_entries) {
      if (state.handle) m_handles.push_back(state.handle);
      direct(&info);
    }
    if (m_handles.empty() ||
        m_destroy(m_handles.data(), static_cast<uint32_t>(m_handles.size())) == REMIXAPI_ERROR_CODE_SUCCESS) {
      m_draw(nullptr);
    }
    m_entries.clear();
    m_draw = nullptr;
    return false;
  }
};
} // namespace ac1rtx::remix
