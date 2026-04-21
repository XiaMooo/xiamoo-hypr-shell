#include "xm/core/pet_core.h"

#include <cmath>
#include <limits>

namespace xm::core {

PetCore::PetCore(PetConfig cfg) : cfg_(cfg) {}

void PetCore::setAnchor(Vec2 anchor) { anchor_ = anchor; }

void PetCore::onDrag(Vec2 newAnchor) {
  anchor_ = newAnchor;
  aboveSinceMs_ = -1;
  belowSinceMs_ = -1;
  draggedSinceLastConsume_ = true;
}

Rect PetCore::petRect() const { return fromCenter(anchor_, cfg_.petWidth, cfg_.petHeight); }

void PetCore::update(const WorldState& world) {
  const Rect rect = petRect();
  const float ratio = occlusion_.occlusionRatio(rect, world.occluders);
  lastOcclusionRatio_ = ratio;

  if (ratio > cfg_.enterOverlayThreshold) {
    if (aboveSinceMs_ < 0) {
      aboveSinceMs_ = world.timestampMs;
    }
  } else {
    aboveSinceMs_ = -1;
  }

  if (ratio < cfg_.leaveOverlayThreshold) {
    if (belowSinceMs_ < 0) {
      belowSinceMs_ = world.timestampMs;
    }
  } else {
    belowSinceMs_ = -1;
  }

  if (mode_ == VisibilityMode::Background && aboveSinceMs_ >= 0 &&
      (world.timestampMs - aboveSinceMs_) >= cfg_.enterOverlayHoldMs) {
    if (const auto escaped = tryEscape(world.occluders); escaped.has_value()) {
      anchor_ = *escaped;
      aboveSinceMs_ = -1;
      return;
    }
    mode_ = VisibilityMode::Overlay;
    aboveSinceMs_ = -1;
    belowSinceMs_ = -1;
    return;
  }

  if (mode_ == VisibilityMode::Overlay && belowSinceMs_ >= 0 &&
      (world.timestampMs - belowSinceMs_) >= cfg_.leaveOverlayHoldMs) {
    mode_ = VisibilityMode::Background;
    aboveSinceMs_ = -1;
    belowSinceMs_ = -1;
  }
}

PetSnapshot PetCore::snapshot() const {
  return PetSnapshot{mode_, anchor_, lastOcclusionRatio_, MotionStyle::Idle};
}

bool PetCore::consumeDragSignal() {
  const bool dragged = draggedSinceLastConsume_;
  draggedSinceLastConsume_ = false;
  return dragged;
}

std::optional<Vec2> PetCore::tryEscape(const std::vector<Rect>& occluders) const {
  const Rect baseline = petRect();
  const float baselineRatio = occlusion_.occlusionRatio(baseline, occluders);

  Vec2 best = anchor_;
  float bestRatio = baselineRatio;
  float bestDistance = std::numeric_limits<float>::max();

  for (float dx = -cfg_.escapeRadius; dx <= cfg_.escapeRadius; dx += cfg_.escapeStep) {
    for (float dy = -cfg_.escapeRadius; dy <= cfg_.escapeRadius; dy += cfg_.escapeStep) {
      if ((dx * dx + dy * dy) > (cfg_.escapeRadius * cfg_.escapeRadius)) {
        continue;
      }

      const Vec2 candidate{anchor_.x + dx, anchor_.y + dy};
      const Rect candidateRect = fromCenter(candidate, cfg_.petWidth, cfg_.petHeight);
      const float ratio = occlusion_.occlusionRatio(candidateRect, occluders);
      const float dist = std::sqrt(dx * dx + dy * dy);

      if (ratio < bestRatio || (std::fabs(ratio - bestRatio) < 0.0001F && dist < bestDistance)) {
        best = candidate;
        bestRatio = ratio;
        bestDistance = dist;
      }
    }
  }

  if (bestRatio < cfg_.leaveOverlayThreshold) {
    return best;
  }
  return std::nullopt;
}

}  // namespace xm::core
