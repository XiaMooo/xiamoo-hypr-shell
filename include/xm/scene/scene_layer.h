#pragma once

#include <string>
#include <vector>

#include "xm/core/geometry.h"

namespace xm::scene {

struct SceneObject {
  xm::core::Rect rect;
  bool enabled{true};
};

class SceneLayer {
 public:
  void clear();
  void addObject(const SceneObject& object);
  void addCentered(xm::core::Vec2 center, float width, float height);
  bool removeAt(xm::core::Vec2 point);
  void loadFromEnv(const char* envValue);
  [[nodiscard]] const std::vector<SceneObject>& objects() const;
  [[nodiscard]] std::vector<xm::core::Rect> colliders() const;

 private:
  std::vector<SceneObject> objects_;
};

}  // namespace xm::scene
