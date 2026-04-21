#include "xm/platform/hypr/hypr_bridge.h"

#include <array>
#include <algorithm>
#include <chrono>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <regex>
#include <stdexcept>
#include <string>
#include <utility>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace xm::platform::hypr {

namespace {
std::int64_t nowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

std::string runCommand(const char* cmd) {
  std::array<char, 256> buffer{};
  std::string out;
  FILE* pipe = popen(cmd, "r");
  if (!pipe) {
    throw std::runtime_error("failed to run command");
  }
  while (fgets(buffer.data(), static_cast<int>(buffer.size()), pipe) != nullptr) {
    out.append(buffer.data());
  }
  (void)pclose(pipe);
  return out;
}

std::optional<std::string> hyprSocketPath() {
  const char* his = std::getenv("HYPRLAND_INSTANCE_SIGNATURE");
  if (his == nullptr || *his == '\0') {
    return std::nullopt;
  }
  const char* runtimeDir = std::getenv("XDG_RUNTIME_DIR");
  if (runtimeDir != nullptr && *runtimeDir != '\0') {
    return std::string(runtimeDir) + "/hypr/" + his + "/.socket.sock";
  }
  return std::string("/run/user/") + std::to_string(::getuid()) + "/hypr/" + his + "/.socket.sock";
}

std::optional<std::string> runIpcJson(const std::string& command) {
  const auto pathOpt = hyprSocketPath();
  if (!pathOpt.has_value()) {
    return std::nullopt;
  }

  const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd < 0) {
    return std::nullopt;
  }

  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  const std::string path = *pathOpt;
  if (path.size() >= sizeof(addr.sun_path)) {
    ::close(fd);
    return std::nullopt;
  }
  std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path.c_str());

  if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
    ::close(fd);
    return std::nullopt;
  }

  const std::string payload = "j/" + command;
  const ssize_t sent = ::send(fd, payload.data(), payload.size(), MSG_NOSIGNAL);
  if (sent != static_cast<ssize_t>(payload.size())) {
    ::close(fd);
    return std::nullopt;
  }
  (void)::shutdown(fd, SHUT_WR);

  std::string out;
  std::array<char, 4096> buf{};
  while (true) {
    const ssize_t n = ::recv(fd, buf.data(), buf.size(), 0);
    if (n > 0) {
      out.append(buf.data(), static_cast<std::size_t>(n));
      continue;
    }
    if (n == 0) {
      break;
    }
    if (errno == EINTR) {
      continue;
    }
    ::close(fd);
    return std::nullopt;
  }

  ::close(fd);
  if (out.empty()) {
    return std::nullopt;
  }
  return out;
}

std::string runJsonQuery(const char* hyprctlFallbackCmd, const std::string& command) {
  const auto ipc = runIpcJson(command);
  if (ipc.has_value()) {
    return *ipc;
  }
  const char* disableFallback = std::getenv("XM_HYPR_DISABLE_HYPRCTL_FALLBACK");
  const bool disabled = disableFallback != nullptr &&
                        (std::strcmp(disableFallback, "1") == 0 || std::strcmp(disableFallback, "true") == 0 ||
                         std::strcmp(disableFallback, "TRUE") == 0 || std::strcmp(disableFallback, "on") == 0);
  if (!disabled) {
    return runCommand(hyprctlFallbackCmd);
  }
  return std::string("{}");
}

std::optional<int> findInt(const std::string& s, const std::string& keyPattern) {
  std::regex rgx(keyPattern);
  std::smatch m;
  if (std::regex_search(s, m, rgx) && m.size() > 1) {
    return std::stoi(m[1].str());
  }
  return std::nullopt;
}

std::optional<float> findFloat(const std::string& s, const std::string& keyPattern) {
  std::regex rgx(keyPattern);
  std::smatch m;
  if (std::regex_search(s, m, rgx) && m.size() > 1) {
    return std::stof(m[1].str());
  }
  return std::nullopt;
}

bool findBool(const std::string& s, const std::string& keyPattern, bool defaultValue) {
  std::regex rgx(keyPattern);
  std::smatch m;
  if (std::regex_search(s, m, rgx) && m.size() > 1) {
    return m[1].str() == "true";
  }
  return defaultValue;
}

std::string findString(const std::string& s, const std::string& keyPattern) {
  std::regex rgx(keyPattern);
  std::smatch m;
  if (std::regex_search(s, m, rgx) && m.size() > 1) {
    return m[1].str();
  }
  return {};
}

std::vector<std::string> splitTopLevelObjects(const std::string& json) {
  std::vector<std::string> out;
  int depth = 0;
  int start = -1;
  bool inString = false;
  bool escaped = false;

  for (std::size_t i = 0; i < json.size(); ++i) {
    const char c = json[i];
    if (inString) {
      if (escaped) {
        escaped = false;
      } else if (c == '\\') {
        escaped = true;
      } else if (c == '"') {
        inString = false;
      }
      continue;
    }
    if (c == '"') {
      inString = true;
      continue;
    }
    if (c == '{') {
      if (depth == 0) {
        start = static_cast<int>(i);
      }
      ++depth;
    } else if (c == '}') {
      --depth;
      if (depth == 0 && start >= 0) {
        out.push_back(json.substr(static_cast<std::size_t>(start), i - static_cast<std::size_t>(start) + 1));
        start = -1;
      }
    }
  }
  return out;
}
}  // namespace

std::pair<int, int> logicalMonitorSize(int rawWidth, int rawHeight, float scale, int transform) {
  const float safeScale = scale > 0.01F ? scale : 1.0F;
  int logicalW = std::max(0, static_cast<int>(std::lround(static_cast<float>(rawWidth) / safeScale)));
  int logicalH = std::max(0, static_cast<int>(std::lround(static_cast<float>(rawHeight) / safeScale)));
  if ((transform % 2) != 0) {
    std::swap(logicalW, logicalH);
  }
  return {logicalW, logicalH};
}

HyprBridge::HyprBridge(IHyprSnapshotProvider& provider) : provider_(provider) {}

bool HyprBridge::shouldTriggerRefresh(const std::string& line) const {
  return line.rfind("openwindow", 0) == 0 || line.rfind("closewindow", 0) == 0 ||
         line.rfind("movewindow", 0) == 0 || line.rfind("movewindowv2", 0) == 0 ||
         line.rfind("workspace", 0) == 0 || line.rfind("workspacev2", 0) == 0 ||
         line.rfind("focusedmon", 0) == 0 || line.rfind("focusedmonv2", 0) == 0 ||
         line.rfind("monitoradded", 0) == 0 || line.rfind("monitorremoved", 0) == 0 ||
         line.rfind("createworkspace", 0) == 0 || line.rfind("destroyworkspace", 0) == 0 ||
         line.rfind("moveworkspace", 0) == 0 || line.rfind("fullscreen", 0) == 0 ||
         line.rfind("changefloatingmode", 0) == 0 || line.rfind("pin", 0) == 0 ||
         line.rfind("activewindow", 0) == 0 || line.rfind("activewindowv2", 0) == 0;
}

bool HyprBridge::onSocket2Line(const std::string& line) { return shouldTriggerRefresh(line); }

Snapshot HyprBridge::refresh() { return provider_.fetch(); }

Snapshot StubSnapshotProvider::fetch() {
  Snapshot s;
  s.timestampMs = nowMs();
  s.activeWorkspaceId = 1;
  s.activeMonitorId = 0;
  return s;
}

Snapshot HyprCtlSnapshotProvider::fetch() {
  Snapshot s;
  s.timestampMs = nowMs();

  try {
    const std::string activeWorkspaceJson =
        runJsonQuery("hyprctl -j activeworkspace 2>/dev/null", "activeworkspace");
    const std::string monitorsJson = runJsonQuery("hyprctl -j monitors all 2>/dev/null", "monitors all");
    const std::string clientsJson = runJsonQuery("hyprctl -j clients 2>/dev/null", "clients");
    const std::string cursorJson = runJsonQuery("hyprctl -j cursorpos 2>/dev/null", "cursorpos");

    s.activeWorkspaceId = findInt(activeWorkspaceJson, R"("id"\s*:\s*(-?\d+))").value_or(0);

    const auto monitorObjects = splitTopLevelObjects(monitorsJson);
    for (const auto& m : monitorObjects) {
      MonitorInfo mi;
      mi.id = findInt(m, R"("id"\s*:\s*(-?\d+))").value_or(0);
      mi.name = findString(m, R"rgx("name"\s*:\s*"([^"]*)")rgx");
      mi.activeWorkspaceId = findInt(m, R"("activeWorkspace"\s*:\s*\{[^}]*"id"\s*:\s*(-?\d+))").value_or(0);
      mi.x = findInt(m, R"("x"\s*:\s*(-?\d+))").value_or(0);
      mi.y = findInt(m, R"("y"\s*:\s*(-?\d+))").value_or(0);
      const int rawWidth = findInt(m, R"("width"\s*:\s*(-?\d+))").value_or(0);
      const int rawHeight = findInt(m, R"("height"\s*:\s*(-?\d+))").value_or(0);
      mi.scale = findFloat(m, R"("scale"\s*:\s*([0-9]+(?:\.[0-9]+)?))").value_or(1.0F);
      mi.transform = findInt(m, R"("transform"\s*:\s*(-?\d+))").value_or(0);
      const auto [logicalW, logicalH] = logicalMonitorSize(rawWidth, rawHeight, mi.scale, mi.transform);
      mi.width = logicalW;
      mi.height = logicalH;
      mi.focused = findBool(m, R"("focused"\s*:\s*(true|false))", false);
      s.monitors.push_back(mi);

      if (mi.focused) {
        s.activeMonitorId = mi.id;
        s.activeMonitorWidth = mi.width;
        s.activeMonitorHeight = mi.height;
      }
    }

    const auto clientObjects = splitTopLevelObjects(clientsJson);
    for (const auto& c : clientObjects) {
      ClientRect cr;
      const auto x = findInt(c, R"("at"\s*:\s*\[\s*(-?\d+)\s*,\s*(-?\d+)\s*\])");
      std::regex yRgx(R"("at"\s*:\s*\[\s*(-?\d+)\s*,\s*(-?\d+)\s*\])");
      std::smatch yMatch;
      int y = 0;
      if (std::regex_search(c, yMatch, yRgx) && yMatch.size() > 2) {
        y = std::stoi(yMatch[2].str());
      }

      std::regex sizeRgx(R"("size"\s*:\s*\[\s*(-?\d+)\s*,\s*(-?\d+)\s*\])");
      std::smatch sizeMatch;
      int w = 0;
      int h = 0;
      if (std::regex_search(c, sizeMatch, sizeRgx) && sizeMatch.size() > 2) {
        w = std::stoi(sizeMatch[1].str());
        h = std::stoi(sizeMatch[2].str());
      }

      cr.rect = xm::core::Rect{static_cast<float>(x.value_or(0)), static_cast<float>(y), static_cast<float>(w),
                               static_cast<float>(h)};
      cr.mapped = findBool(c, R"("mapped"\s*:\s*(true|false))", true);
      cr.pinned = findBool(c, R"("pinned"\s*:\s*(true|false))", false);
      cr.workspaceId = findInt(c, R"("workspace"\s*:\s*\{[^}]*"id"\s*:\s*(-?\d+))").value_or(0);
      cr.monitorId = findInt(c, R"("monitor"\s*:\s*(-?\d+))").value_or(0);
      cr.className = findString(c, R"rgx("class"\s*:\s*"([^"]*)")rgx");
      cr.floating = findBool(c, R"("floating"\s*:\s*(true|false))", false);
      const bool fullscreenBool = findBool(c, R"("fullscreen"\s*:\s*(true|false))", false);
      const int fullscreenInt = findInt(c, R"("fullscreen"\s*:\s*(-?\d+))").value_or(0);
      cr.fullscreen = fullscreenBool || (fullscreenInt != 0);
      s.clients.push_back(cr);
    }

    s.cursorX = findFloat(cursorJson, R"("x"\s*:\s*(-?[0-9]+(?:\.[0-9]+)?))").value_or(-1.0F);
    s.cursorY = findFloat(cursorJson, R"("y"\s*:\s*(-?[0-9]+(?:\.[0-9]+)?))").value_or(-1.0F);
  } catch (...) {
    // fail-open: return the partial snapshot we have.
  }

  return s;
}

}  // namespace xm::platform::hypr
