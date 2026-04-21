#include "xm/core/geometry.h"

#include <algorithm>

namespace xm::core {

float area(const Rect& r) {
  if (r.w <= 0.0F || r.h <= 0.0F) {
    return 0.0F;
  }
  return r.w * r.h;
}

bool intersects(const Rect& a, const Rect& b) {
  return !(a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y);
}

Rect intersection(const Rect& a, const Rect& b) {
  const float x1 = std::max(a.x, b.x);
  const float y1 = std::max(a.y, b.y);
  const float x2 = std::min(a.x + a.w, b.x + b.w);
  const float y2 = std::min(a.y + a.h, b.y + b.h);
  if (x2 <= x1 || y2 <= y1) {
    return {};
  }
  return Rect{x1, y1, x2 - x1, y2 - y1};
}

Rect fromCenter(const Vec2& c, float w, float h) {
  return Rect{c.x - (w * 0.5F), c.y - (h * 0.5F), w, h};
}

}  // namespace xm::core
