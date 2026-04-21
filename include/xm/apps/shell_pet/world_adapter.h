#pragma once

#include "xm/core/pet_core.h"
#include "xm/platform/hypr/hypr_bridge.h"

namespace xm::apps::shell_pet {

class WorldAdapter {
 public:
  xm::core::WorldState adapt(const xm::platform::hypr::Snapshot& snapshot, int monitorId) const;
  std::vector<xm::core::Rect> escapeOccluders(const xm::platform::hypr::Snapshot& snapshot, int monitorId) const;
};

}  // namespace xm::apps::shell_pet
