#pragma once

#include <vector>

#include "xm/core/geometry.h"

namespace xm::core {

class OcclusionCalculator {
 public:
  float occlusionRatio(const Rect& target, const std::vector<Rect>& occluders) const;
};

}  // namespace xm::core
