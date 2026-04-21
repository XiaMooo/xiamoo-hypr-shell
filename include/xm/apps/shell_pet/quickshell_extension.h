#pragma once

#include <string>

namespace xm::apps::shell_pet {

class QuickShellExtension {
 public:
  [[nodiscard]] bool enabled() const;
  bool triggerInteraction(const std::string& action) const;
};

}  // namespace xm::apps::shell_pet
