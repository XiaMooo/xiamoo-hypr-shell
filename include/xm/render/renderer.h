#pragma once

#include <string>

#include "xm/core/pet_core.h"

namespace xm::render {

class Renderer {
 public:
  bool initialize();
  void draw(const xm::core::PetSnapshot& pet);
  [[nodiscard]] std::string backendName() const;
};

}  // namespace xm::render
