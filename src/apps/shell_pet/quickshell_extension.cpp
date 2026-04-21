#include "xm/apps/shell_pet/quickshell_extension.h"

#include <cstdlib>

namespace xm::apps::shell_pet {

bool QuickShellExtension::enabled() const {
#ifdef XM_ENABLE_QUICKSHELL
  return true;
#else
  return std::getenv("XM_QUICKSHELL_ENABLE") != nullptr;
#endif
}

bool QuickShellExtension::triggerInteraction(const std::string& action) const {
  if (!enabled()) {
    return false;
  }

  // v1 keeps integration fail-open. This hook can be replaced with qshell IPC later.
  return !action.empty();
}

}  // namespace xm::apps::shell_pet
