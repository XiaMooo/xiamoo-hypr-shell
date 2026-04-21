#include "xm/core/occlusion.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace xm::core {

float OcclusionCalculator::occlusionRatio(const Rect& target, const std::vector<Rect>& occluders) const {
  const float targetArea = area(target);
  if (targetArea <= 0.0F || occluders.empty()) {
    return 0.0F;
  }

  std::vector<float> xCuts;
  xCuts.reserve((occluders.size() + 1U) * 2U);
  xCuts.push_back(target.x);
  xCuts.push_back(target.x + target.w);

  std::vector<Rect> clipped;
  clipped.reserve(occluders.size());

  for (const Rect& r : occluders) {
    const Rect c = intersection(target, r);
    if (area(c) <= 0.0F) {
      continue;
    }
    clipped.push_back(c);
    xCuts.push_back(c.x);
    xCuts.push_back(c.x + c.w);
  }

  if (clipped.empty()) {
    return 0.0F;
  }

  std::sort(xCuts.begin(), xCuts.end());
  xCuts.erase(std::unique(xCuts.begin(), xCuts.end(), [](float a, float b) {
                return std::fabs(a - b) < 0.0001F;
              }),
              xCuts.end());

  float covered = 0.0F;
  for (std::size_t i = 1; i < xCuts.size(); ++i) {
    const float xl = xCuts[i - 1];
    const float xr = xCuts[i];
    if (xr <= xl) {
      continue;
    }

    std::vector<std::pair<float, float>> spans;
    for (const Rect& c : clipped) {
      if (c.x < xr && (c.x + c.w) > xl) {
        spans.emplace_back(c.y, c.y + c.h);
      }
    }
    if (spans.empty()) {
      continue;
    }

    std::sort(spans.begin(), spans.end());
    float mergedStart = spans.front().first;
    float mergedEnd = spans.front().second;
    float yCovered = 0.0F;

    for (std::size_t si = 1; si < spans.size(); ++si) {
      const auto [s, e] = spans[si];
      if (s > mergedEnd) {
        yCovered += (mergedEnd - mergedStart);
        mergedStart = s;
        mergedEnd = e;
      } else {
        mergedEnd = std::max(mergedEnd, e);
      }
    }
    yCovered += (mergedEnd - mergedStart);

    covered += (xr - xl) * yCovered;
  }

  return std::clamp(covered / targetArea, 0.0F, 1.0F);
}

}  // namespace xm::core
