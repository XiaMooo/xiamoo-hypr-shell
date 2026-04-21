#pragma once

#include <cstdint>

namespace xm::core {

struct Vec2 {
  float x{0.0F};
  float y{0.0F};
};

struct Rect {
  float x{0.0F};
  float y{0.0F};
  float w{0.0F};
  float h{0.0F};
};

float area(const Rect& r);
bool intersects(const Rect& a, const Rect& b);
Rect intersection(const Rect& a, const Rect& b);
Rect fromCenter(const Vec2& c, float w, float h);

}  // namespace xm::core
