#include "xm/render/renderer.h"

#include <cstdlib>
#include <iostream>

namespace xm::render {

namespace {
bool renderLogEnabled() {
  return std::getenv("XM_RENDER_LOG") != nullptr;
}
}  // namespace

bool Renderer::initialize() { return true; }

void Renderer::draw(const xm::core::PetSnapshot& pet) {
  if (!renderLogEnabled()) {
    return;
  }
  const char* mode = pet.mode == xm::core::VisibilityMode::Background ? "background" : "overlay";
  std::cout << "[render:" << backendName() << "] mode=" << mode << " anchor=(" << pet.anchor.x << ", "
            << pet.anchor.y << ") occ=" << pet.lastOcclusionRatio << '\n';
}

std::string Renderer::backendName() const {
#ifdef XM_ENABLE_VULKAN
  return "vulkan-stub";
#else
  return "cpu-stub";
#endif
}

}  // namespace xm::render
