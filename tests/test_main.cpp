#include <cassert>
#include <cmath>
#include <iostream>

#include "xm/apps/shell_pet/world_adapter.h"
#include "xm/core/occlusion.h"
#include "xm/core/pet_core.h"
#include "xm/platform/hypr/hypr_bridge.h"
#include "xm/scene/scene_layer.h"

namespace {

void testOcclusionRatio() {
  xm::core::OcclusionCalculator calc;
  const xm::core::Rect pet{0, 0, 100, 100};
  const std::vector<xm::core::Rect> windows{{0, 0, 50, 100}};
  const float ratio = calc.occlusionRatio(pet, windows);
  assert(std::fabs(ratio - 0.5F) < 0.001F);
}

void testHysteresisOverlayEnterLeave() {
  xm::core::PetConfig cfg;
  cfg.enterOverlayThreshold = 0.45F;
  cfg.leaveOverlayThreshold = 0.10F;
  cfg.enterOverlayHoldMs = 100;
  cfg.leaveOverlayHoldMs = 200;
  cfg.escapeRadius = 0.0F;

  xm::core::PetCore pet(cfg);
  pet.setAnchor({90, 90});

  xm::core::WorldState world;
  world.occluders = {{0, 0, 220, 220}};

  world.timestampMs = 0;
  pet.update(world);
  assert(pet.snapshot().mode == xm::core::VisibilityMode::Background);

  world.timestampMs = 120;
  pet.update(world);
  assert(pet.snapshot().mode == xm::core::VisibilityMode::Overlay);

  world.occluders.clear();
  world.timestampMs = 250;
  pet.update(world);
  assert(pet.snapshot().mode == xm::core::VisibilityMode::Overlay);

  world.timestampMs = 470;
  pet.update(world);
  assert(pet.snapshot().mode == xm::core::VisibilityMode::Background);
}

void testWorldAdapterFiltersWorkspace() {
  xm::apps::shell_pet::WorldAdapter adapter;
  xm::platform::hypr::Snapshot s;
  s.timestampMs = 1;
  s.activeWorkspaceId = 2;
  s.clients = {
      {xm::core::Rect{0, 0, 100, 100}, true, false, 1, 0, "A"},
      {xm::core::Rect{0, 0, 120, 120}, true, false, 2, 0, "B"},
      {xm::core::Rect{0, 0, 80, 80}, true, true, 1, 0, "Pinned"},
  };

  const auto w = adapter.adapt(s, 0);
  assert(w.occluders.size() == 2);
}

void testEscapeOccludersIgnoreTiling() {
  xm::apps::shell_pet::WorldAdapter adapter;
  xm::platform::hypr::Snapshot s;
  s.timestampMs = 1;
  s.activeWorkspaceId = 1;
  s.clients = {
      {xm::core::Rect{0, 0, 100, 100}, true, false, 1, 0, "TileA", false, false},
      {xm::core::Rect{120, 0, 100, 100}, true, false, 1, 0, "FloatA", true, false},
      {xm::core::Rect{240, 0, 100, 100}, true, false, 1, 0, "FsA", false, true},
  };

  const auto esc = adapter.escapeOccluders(s, 0);
  assert(esc.size() == 2);
}

void testSceneLayerParse() {
  xm::scene::SceneLayer layer;
  layer.loadFromEnv("10,20,30,40;100,120,80,60;bad-token");
  const auto c = layer.colliders();
  assert(c.size() == 2);
  assert(std::fabs(c[0].x - 10.0F) < 0.001F);
  assert(std::fabs(c[1].w - 80.0F) < 0.001F);
}

void testSceneLayerAddRemove() {
  xm::scene::SceneLayer layer;
  layer.addCentered({200.0F, 200.0F}, 100.0F, 80.0F);
  assert(layer.colliders().size() == 1);
  const bool erased = layer.removeAt({200.0F, 200.0F});
  assert(erased);
  assert(layer.colliders().empty());
}

void testLogicalMonitorSizeNormalization() {
  {
    const auto [w, h] = xm::platform::hypr::logicalMonitorSize(2560, 1600, 2.0F, 0);
    assert(w == 1280);
    assert(h == 800);
  }
  {
    const auto [w, h] = xm::platform::hypr::logicalMonitorSize(3840, 2160, 2.0F, 1);
    assert(w == 1080);
    assert(h == 1920);
  }
}

}  // namespace

int main() {
  testOcclusionRatio();
  testHysteresisOverlayEnterLeave();
  testWorldAdapterFiltersWorkspace();
  testEscapeOccludersIgnoreTiling();
  testSceneLayerParse();
  testSceneLayerAddRemove();
  testLogicalMonitorSizeNormalization();

  std::cout << "All tests passed\n";
  return 0;
}
