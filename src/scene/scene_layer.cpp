#include "xm/scene/scene_layer.h"

#include <cstddef>
#include <cstdlib>
#include <sstream>

namespace xm::scene {

namespace {
bool parseRectToken(const std::string& token, xm::core::Rect& rect) {
  std::stringstream ss(token);
  std::string part;
  float vals[4]{0.0F, 0.0F, 0.0F, 0.0F};
  int idx = 0;
  while (std::getline(ss, part, ',') && idx < 4) {
    try {
      vals[idx++] = std::stof(part);
    } catch (...) {
      return false;
    }
  }
  if (idx != 4) {
    return false;
  }
  if (vals[2] <= 0.0F || vals[3] <= 0.0F) {
    return false;
  }
  rect = xm::core::Rect{vals[0], vals[1], vals[2], vals[3]};
  return true;
}

bool containsPoint(const xm::core::Rect& r, xm::core::Vec2 p) {
  return p.x >= r.x && p.y >= r.y && p.x <= (r.x + r.w) && p.y <= (r.y + r.h);
}
}  // namespace

void SceneLayer::clear() { objects_.clear(); }

void SceneLayer::addObject(const SceneObject& object) {
  if (!object.enabled) {
    return;
  }
  if (object.rect.w <= 0.0F || object.rect.h <= 0.0F) {
    return;
  }
  objects_.push_back(object);
}

void SceneLayer::addCentered(xm::core::Vec2 center, float width, float height) {
  if (width <= 0.0F || height <= 0.0F) {
    return;
  }
  addObject(SceneObject{xm::core::Rect{center.x - width * 0.5F, center.y - height * 0.5F, width, height}, true});
}

bool SceneLayer::removeAt(xm::core::Vec2 point) {
  for (std::size_t i = objects_.size(); i > 0; --i) {
    const std::size_t idx = i - 1;
    if (objects_[idx].enabled && containsPoint(objects_[idx].rect, point)) {
      objects_.erase(objects_.begin() + static_cast<std::ptrdiff_t>(idx));
      return true;
    }
  }
  return false;
}

void SceneLayer::loadFromEnv(const char* envValue) {
  objects_.clear();
  if (envValue == nullptr || *envValue == '\0') {
    return;
  }

  std::stringstream all(envValue);
  std::string token;
  while (std::getline(all, token, ';')) {
    if (token.empty()) {
      continue;
    }
    xm::core::Rect rect;
    if (!parseRectToken(token, rect)) {
      continue;
    }
    addObject(SceneObject{rect, true});
  }
}

const std::vector<SceneObject>& SceneLayer::objects() const { return objects_; }

std::vector<xm::core::Rect> SceneLayer::colliders() const {
  std::vector<xm::core::Rect> out;
  out.reserve(objects_.size());
  for (const auto& obj : objects_) {
    if (obj.enabled) {
      out.push_back(obj.rect);
    }
  }
  return out;
}

}  // namespace xm::scene
