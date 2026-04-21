#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "xm/core/geometry.h"
#include "xm/core/occlusion.h"

namespace xm::core {

enum class VisibilityMode {
  Background,
  Overlay,
};

enum class MotionStyle {
  Idle,
  WalkEscape,
  FlyEscape,
};

struct PetConfig {
  float petWidth{180.0F};
  float petHeight{180.0F};
  float enterOverlayThreshold{0.45F};
  float leaveOverlayThreshold{0.10F};
  std::int64_t enterOverlayHoldMs{120};
  std::int64_t leaveOverlayHoldMs{500};
  float escapeRadius{320.0F};
  float escapeStep{40.0F};
};

struct WorldState {
  std::int64_t timestampMs{0};
  std::vector<Rect> occluders;
};

struct PetSnapshot {
  VisibilityMode mode{VisibilityMode::Background};
  Vec2 anchor;
  float lastOcclusionRatio{0.0F};
  MotionStyle motionStyle{MotionStyle::Idle};
};

class PetCore {
 public:
  explicit PetCore(PetConfig cfg = {});

  void setAnchor(Vec2 anchor);
  void onDrag(Vec2 newAnchor);
  void update(const WorldState& world);
  bool consumeDragSignal();

  [[nodiscard]] PetSnapshot snapshot() const;
  [[nodiscard]] Rect petRect() const;

 private:
  std::optional<Vec2> tryEscape(const std::vector<Rect>& occluders) const;

  PetConfig cfg_;
  VisibilityMode mode_{VisibilityMode::Background};
  Vec2 anchor_{200.0F, 200.0F};
  std::int64_t aboveSinceMs_{-1};
  std::int64_t belowSinceMs_{-1};
  float lastOcclusionRatio_{0.0F};
  bool draggedSinceLastConsume_{false};
  OcclusionCalculator occlusion_;
};

}  // namespace xm::core
