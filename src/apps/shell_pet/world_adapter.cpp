#include "xm/apps/shell_pet/world_adapter.h"

namespace xm::apps::shell_pet {

xm::core::WorldState WorldAdapter::adapt(const xm::platform::hypr::Snapshot& snapshot, int monitorId) const {
  xm::core::WorldState world;
  world.timestampMs = snapshot.timestampMs;
  int monitorOffsetX = 0;
  int monitorOffsetY = 0;
  bool hasMonitorOffset = false;
  for (const auto& m : snapshot.monitors) {
    if (m.id == monitorId) {
      monitorOffsetX = m.x;
      monitorOffsetY = m.y;
      hasMonitorOffset = true;
      break;
    }
  }

  for (const auto& c : snapshot.clients) {
    if (!c.mapped) {
      continue;
    }
    if (c.workspaceId != snapshot.activeWorkspaceId && !c.pinned) {
      continue;
    }
    if (c.monitorId != monitorId && !c.pinned) {
      continue;
    }
    xm::core::Rect r = c.rect;
    if (hasMonitorOffset) {
      r.x -= static_cast<float>(monitorOffsetX);
      r.y -= static_cast<float>(monitorOffsetY);
    }
    world.occluders.push_back(r);
  }

  return world;
}

std::vector<xm::core::Rect> WorldAdapter::escapeOccluders(const xm::platform::hypr::Snapshot& snapshot,
                                                          int monitorId) const {
  std::vector<xm::core::Rect> out;
  int monitorOffsetX = 0;
  int monitorOffsetY = 0;
  bool hasMonitorOffset = false;
  for (const auto& m : snapshot.monitors) {
    if (m.id == monitorId) {
      monitorOffsetX = m.x;
      monitorOffsetY = m.y;
      hasMonitorOffset = true;
      break;
    }
  }
  for (const auto& c : snapshot.clients) {
    if (!c.mapped) {
      continue;
    }
    if (c.workspaceId != snapshot.activeWorkspaceId && !c.pinned) {
      continue;
    }
    if (c.monitorId != monitorId && !c.pinned) {
      continue;
    }
    // Escape should react to movable pressure sources only, not tiling rearrangements.
    if (!(c.floating || c.fullscreen)) {
      continue;
    }
    xm::core::Rect r = c.rect;
    if (hasMonitorOffset) {
      r.x -= static_cast<float>(monitorOffsetX);
      r.y -= static_cast<float>(monitorOffsetY);
    }
    out.push_back(r);
  }
  return out;
}

}  // namespace xm::apps::shell_pet
