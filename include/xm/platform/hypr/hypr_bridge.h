#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "xm/core/geometry.h"

namespace xm::platform::hypr {

struct ClientRect {
  xm::core::Rect rect;
  bool mapped{true};
  bool pinned{false};
  int workspaceId{0};
  int monitorId{0};
  std::string className;
  bool floating{false};
  bool fullscreen{false};
};

struct MonitorInfo {
  int id{0};
  std::string name;
  int activeWorkspaceId{0};
  int x{0};
  int y{0};
  int width{0};
  int height{0};
  int transform{0};
  float scale{1.0F};
  bool focused{false};
};

struct Snapshot {
  std::int64_t timestampMs{0};
  int activeWorkspaceId{0};
  int activeMonitorId{0};
  int activeMonitorWidth{0};
  int activeMonitorHeight{0};
  float cursorX{-1.0F};
  float cursorY{-1.0F};
  std::vector<ClientRect> clients;
  std::vector<MonitorInfo> monitors;
};

class IHyprSnapshotProvider {
 public:
  virtual ~IHyprSnapshotProvider() = default;
  virtual Snapshot fetch() = 0;
};

class HyprBridge {
 public:
  explicit HyprBridge(IHyprSnapshotProvider& provider);

  bool onSocket2Line(const std::string& line);
  Snapshot refresh();

 private:
  bool shouldTriggerRefresh(const std::string& line) const;

  IHyprSnapshotProvider& provider_;
};

class StubSnapshotProvider : public IHyprSnapshotProvider {
 public:
  Snapshot fetch() override;
};

class HyprCtlSnapshotProvider : public IHyprSnapshotProvider {
 public:
  Snapshot fetch() override;
};

std::pair<int, int> logicalMonitorSize(int rawWidth, int rawHeight, float scale, int transform);

}  // namespace xm::platform::hypr
