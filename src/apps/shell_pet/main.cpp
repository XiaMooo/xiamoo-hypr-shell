#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <queue>
#include <string>
#include <thread>

#include "xm/apps/shell_pet/quickshell_extension.h"
#include "xm/apps/shell_pet/world_adapter.h"
#include "xm/core/pet_core.h"
#include "xm/platform/hypr/hypr_bridge.h"
#include "xm/scene/scene_layer.h"
#ifdef XM_ENABLE_WAYLAND
#include "xm/platform/wayland/layer_shell_runtime.h"
#endif
#include "xm/render/renderer.h"

using namespace std::chrono_literals;

namespace {
float envFloat(const char* key, float fallback, float minV, float maxV) {
  const char* raw = std::getenv(key);
  if (raw == nullptr) {
    return fallback;
  }
  try {
    const float parsed = std::stof(raw);
    return std::clamp(parsed, minV, maxV);
  } catch (...) {
    return fallback;
  }
}

int envInt(const char* key, int fallback, int minV, int maxV) {
  const char* raw = std::getenv(key);
  if (raw == nullptr) {
    return fallback;
  }
  try {
    const int parsed = std::stoi(raw);
    return std::clamp(parsed, minV, maxV);
  } catch (...) {
    return fallback;
  }
}

bool envBool(const char* key, bool fallback) {
  const char* raw = std::getenv(key);
  if (raw == nullptr) {
    return fallback;
  }
  const std::string v(raw);
  if (v == "0" || v == "false" || v == "False" || v == "off" || v == "OFF") {
    return false;
  }
  if (v == "1" || v == "true" || v == "True" || v == "on" || v == "ON") {
    return true;
  }
  return fallback;
}

std::int64_t nowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

xm::platform::hypr::Snapshot makeDemoSnapshot(int tick) {
  xm::platform::hypr::Snapshot s;
  s.timestampMs = nowMs();
  s.activeWorkspaceId = 1;
  s.activeMonitorId = 0;

  if (tick >= 8 && tick <= 24) {
    s.clients.push_back(xm::platform::hypr::ClientRect{xm::core::Rect{100.0F, 100.0F, 500.0F, 500.0F}, true,
                                                       false, 1, 0, "DemoWindow"});
  }
  return s;
}

xm::core::Vec2 clampAnchor(const xm::core::Vec2& anchor, int monitorW, int monitorH) {
  constexpr float petW = 180.0F;
  constexpr float petH = 180.0F;
  xm::core::Vec2 out = anchor;
  if (monitorW > 0) {
    out.x = std::clamp(out.x, petW * 0.5F, static_cast<float>(monitorW) - petW * 0.5F);
  }
  if (monitorH > 0) {
    out.y = std::clamp(out.y, petH * 0.5F, static_cast<float>(monitorH) - petH * 0.5F);
  }
  return out;
}

std::pair<int, int> monitorSizeFor(const xm::platform::hypr::Snapshot& snapshot, int monitorId) {
  for (const auto& m : snapshot.monitors) {
    if (m.id == monitorId) {
      return {m.width, m.height};
    }
  }
  if (!snapshot.monitors.empty()) {
    const auto& m = snapshot.monitors.front();
    return {m.width, m.height};
  }
  return {snapshot.activeMonitorWidth, snapshot.activeMonitorHeight};
}

std::uint64_t escapeSignature(const std::vector<xm::core::Rect>& occluders) {
  // Quantized signature: robust against tiny jitter, sensitive to topology changes.
  auto mix = [](std::uint64_t seed, std::uint64_t v) {
    seed ^= v + 0x9e3779b97f4a7c15ULL + (seed << 6U) + (seed >> 2U);
    return seed;
  };
  std::uint64_t h = 1469598103934665603ULL;
  h = mix(h, static_cast<std::uint64_t>(occluders.size()));
  for (const auto& r : occluders) {
    const int qx = static_cast<int>(std::lround(r.x / 40.0F));
    const int qy = static_cast<int>(std::lround(r.y / 40.0F));
    const int qw = static_cast<int>(std::lround(r.w / 40.0F));
    const int qh = static_cast<int>(std::lround(r.h / 40.0F));
    const std::uint64_t packed = (static_cast<std::uint64_t>(qx & 0xFFFF) << 48U) |
                                 (static_cast<std::uint64_t>(qy & 0xFFFF) << 32U) |
                                 (static_cast<std::uint64_t>(qw & 0xFFFF) << 16U) |
                                 static_cast<std::uint64_t>(qh & 0xFFFF);
    h = mix(h, packed);
  }
  return h;
}

bool intersectsAny(const xm::core::Rect& rect, const std::vector<xm::core::Rect>& blockers) {
  for (const auto& b : blockers) {
    if (xm::core::intersects(rect, b)) {
      return true;
    }
  }
  return false;
}

bool canTraverseLine(const xm::core::Vec2& from, const xm::core::Vec2& to, float petW, float petH,
                     const std::vector<xm::core::Rect>& blockers) {
  if (blockers.empty()) {
    return true;
  }
  const float dx = to.x - from.x;
  const float dy = to.y - from.y;
  const float dist = std::sqrt(dx * dx + dy * dy);
  const int steps = std::max(1, static_cast<int>(std::ceil(dist / 48.0F)));
  for (int i = 1; i <= steps; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(steps);
    const xm::core::Vec2 p{from.x + dx * t, from.y + dy * t};
    if (intersectsAny(xm::core::fromCenter(p, petW, petH), blockers)) {
      return false;
    }
  }
  return true;
}

std::optional<std::vector<xm::core::Vec2>> buildAStarPath(const xm::core::Vec2& from, const xm::core::Vec2& to,
                                                          int monitorW, int monitorH, float petW, float petH,
                                                          const std::vector<xm::core::Rect>& blockers) {
  if (blockers.empty()) {
    return std::vector<xm::core::Vec2>{to};
  }
  const float cellStep = envFloat("XM_ASTAR_CELL", 32.0F, 16.0F, 80.0F);
  if (monitorW <= 0 || monitorH <= 0) {
    return std::nullopt;
  }

  const int nx = std::max(1, static_cast<int>(std::floor((static_cast<float>(monitorW) - petW) / cellStep)) + 1);
  const int ny = std::max(1, static_cast<int>(std::floor((static_cast<float>(monitorH) - petH) / cellStep)) + 1);
  const int n = nx * ny;
  if (n <= 0 || n > 12000) {
    return std::nullopt;
  }

  auto centerX = [&](int ix) { return petW * 0.5F + static_cast<float>(ix) * cellStep; };
  auto centerY = [&](int iy) { return petH * 0.5F + static_cast<float>(iy) * cellStep; };
  auto idx = [&](int ix, int iy) { return iy * nx + ix; };
  auto clampCellX = [&](float x) {
    return std::clamp(static_cast<int>(std::lround((x - petW * 0.5F) / cellStep)), 0, nx - 1);
  };
  auto clampCellY = [&](float y) {
    return std::clamp(static_cast<int>(std::lround((y - petH * 0.5F) / cellStep)), 0, ny - 1);
  };

  std::vector<std::uint8_t> blocked(static_cast<std::size_t>(n), 0);
  for (int iy = 0; iy < ny; ++iy) {
    for (int ix = 0; ix < nx; ++ix) {
      const auto r = xm::core::fromCenter({centerX(ix), centerY(iy)}, petW, petH);
      blocked[static_cast<std::size_t>(idx(ix, iy))] = intersectsAny(r, blockers) ? 1U : 0U;
    }
  }

  const int sx = clampCellX(from.x);
  const int sy = clampCellY(from.y);
  const int gx = clampCellX(to.x);
  const int gy = clampCellY(to.y);
  const int s = idx(sx, sy);
  const int g = idx(gx, gy);
  if (blocked[static_cast<std::size_t>(s)] != 0U || blocked[static_cast<std::size_t>(g)] != 0U) {
    return std::nullopt;
  }
  if (s == g) {
    return std::vector<xm::core::Vec2>{to};
  }

  struct Node {
    float f;
    int id;
    bool operator>(const Node& other) const { return f > other.f; }
  };
  auto heuristic = [&](int idCell) {
    const int cy = idCell / nx;
    const int cx = idCell - cy * nx;
    const float dx = static_cast<float>(cx - gx);
    const float dy = static_cast<float>(cy - gy);
    return std::sqrt(dx * dx + dy * dy);
  };

  std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
  std::vector<float> gScore(static_cast<std::size_t>(n), std::numeric_limits<float>::infinity());
  std::vector<int> parent(static_cast<std::size_t>(n), -1);
  std::vector<std::uint8_t> closed(static_cast<std::size_t>(n), 0);

  gScore[static_cast<std::size_t>(s)] = 0.0F;
  open.push(Node{heuristic(s), s});
  int expansions = 0;
  constexpr int kMaxExpansions = 4000;
  constexpr std::array<int, 8> kDx{1, -1, 0, 0, 1, 1, -1, -1};
  constexpr std::array<int, 8> kDy{0, 0, 1, -1, 1, -1, 1, -1};

  while (!open.empty() && expansions < kMaxExpansions) {
    const Node cur = open.top();
    open.pop();
    if (closed[static_cast<std::size_t>(cur.id)] != 0U) {
      continue;
    }
    closed[static_cast<std::size_t>(cur.id)] = 1U;
    ++expansions;
    if (cur.id == g) {
      std::vector<int> rev;
      int p = g;
      while (p >= 0) {
        rev.push_back(p);
        if (p == s) {
          break;
        }
        p = parent[static_cast<std::size_t>(p)];
      }
      if (rev.empty() || rev.back() != s) {
        return std::nullopt;
      }
      std::reverse(rev.begin(), rev.end());
      std::vector<xm::core::Vec2> path;
      path.reserve(rev.size());
      for (std::size_t i = 1; i < rev.size(); ++i) {
        const int nid = rev[i];
        const int py = nid / nx;
        const int px = nid - py * nx;
        path.push_back(xm::core::Vec2{centerX(px), centerY(py)});
      }
      if (path.empty()) {
        path.push_back(to);
      } else {
        path.back() = to;
      }
      return path;
    }
    const int cy = cur.id / nx;
    const int cx = cur.id - cy * nx;
    const float curG = gScore[static_cast<std::size_t>(cur.id)];
    for (std::size_t k = 0; k < kDx.size(); ++k) {
      const int nxCell = cx + kDx[k];
      const int nyCell = cy + kDy[k];
      if (nxCell < 0 || nyCell < 0 || nxCell >= nx || nyCell >= ny) {
        continue;
      }
      const int nid = idx(nxCell, nyCell);
      if (blocked[static_cast<std::size_t>(nid)] != 0U || closed[static_cast<std::size_t>(nid)] != 0U) {
        continue;
      }
      if (k >= 4) {
        // Forbid corner cutting on diagonal moves: both side-adjacent cells must be free.
        const int sideA = idx(cx + kDx[k], cy);
        const int sideB = idx(cx, cy + kDy[k]);
        if (blocked[static_cast<std::size_t>(sideA)] != 0U || blocked[static_cast<std::size_t>(sideB)] != 0U) {
          continue;
        }
      }
      const float stepCost = (k >= 4) ? 1.4142135F : 1.0F;
      const float tentative = curG + stepCost;
      if (tentative < gScore[static_cast<std::size_t>(nid)]) {
        gScore[static_cast<std::size_t>(nid)] = tentative;
        parent[static_cast<std::size_t>(nid)] = cur.id;
        open.push(Node{tentative + heuristic(nid), nid});
      }
    }
  }
  return std::nullopt;
}

std::optional<xm::core::Vec2> findBestReachableEscape(const xm::core::Vec2& anchor, int monitorW, int monitorH, float petW,
                                                       float petH, const std::vector<xm::core::Rect>& navBlockers,
                                                       const std::vector<xm::core::Rect>& driveOccluders,
                                                       const std::vector<xm::core::Rect>& worldOccluders) {
  if (monitorW <= 0 || monitorH <= 0) {
    return std::nullopt;
  }
  const float cellStep = envFloat("XM_ASTAR_CELL", 32.0F, 16.0F, 80.0F);
  const int nx = std::max(1, static_cast<int>(std::floor((static_cast<float>(monitorW) - petW) / cellStep)) + 1);
  const int ny = std::max(1, static_cast<int>(std::floor((static_cast<float>(monitorH) - petH) / cellStep)) + 1);
  if (nx * ny <= 0 || nx * ny > 20000) {
    return std::nullopt;
  }

  auto centerX = [&](int ix) { return petW * 0.5F + static_cast<float>(ix) * cellStep; };
  auto centerY = [&](int iy) { return petH * 0.5F + static_cast<float>(iy) * cellStep; };
  auto idx = [&](int ix, int iy) { return iy * nx + ix; };
  auto clampCellX = [&](float x) {
    return std::clamp(static_cast<int>(std::lround((x - petW * 0.5F) / cellStep)), 0, nx - 1);
  };
  auto clampCellY = [&](float y) {
    return std::clamp(static_cast<int>(std::lround((y - petH * 0.5F) / cellStep)), 0, ny - 1);
  };

  std::vector<std::uint8_t> blocked(static_cast<std::size_t>(nx * ny), 0);
  for (int iy = 0; iy < ny; ++iy) {
    for (int ix = 0; ix < nx; ++ix) {
      blocked[static_cast<std::size_t>(idx(ix, iy))] =
          intersectsAny(xm::core::fromCenter({centerX(ix), centerY(iy)}, petW, petH), navBlockers) ? 1U : 0U;
    }
  }

  const int sx = clampCellX(anchor.x);
  const int sy = clampCellY(anchor.y);
  const int s = idx(sx, sy);
  if (blocked[static_cast<std::size_t>(s)] != 0U) {
    return std::nullopt;
  }

  xm::core::OcclusionCalculator calc;
  const float baseDrive = calc.occlusionRatio(xm::core::fromCenter(anchor, petW, petH), driveOccluders);
  const float baseWorld = calc.occlusionRatio(xm::core::fromCenter(anchor, petW, petH), worldOccluders);
  const float diag = std::sqrt(static_cast<float>(monitorW * monitorW + monitorH * monitorH));
  const float stickiness = envFloat("XM_STICKINESS", 0.14F, 0.0F, 0.80F);

  std::queue<int> q;
  std::vector<std::uint8_t> vis(static_cast<std::size_t>(nx * ny), 0);
  q.push(s);
  vis[static_cast<std::size_t>(s)] = 1U;

  std::optional<xm::core::Vec2> best;
  float bestScore = std::numeric_limits<float>::infinity();
  constexpr std::array<int, 8> kDx{1, -1, 0, 0, 1, 1, -1, -1};
  constexpr std::array<int, 8> kDy{0, 0, 1, -1, 1, -1, 1, -1};
  int expanded = 0;
  constexpr int kMaxExpand = 12000;
  while (!q.empty() && expanded < kMaxExpand) {
    const int cur = q.front();
    q.pop();
    ++expanded;
    const int cy = cur / nx;
    const int cx = cur - cy * nx;
    const xm::core::Vec2 c{centerX(cx), centerY(cy)};
    const auto rect = xm::core::fromCenter(c, petW, petH);
    const float drive = calc.occlusionRatio(rect, driveOccluders);
    const float world = calc.occlusionRatio(rect, worldOccluders);
    const float dx = c.x - anchor.x;
    const float dy = c.y - anchor.y;
    const float dNorm = diag > 1.0F ? (std::sqrt(dx * dx + dy * dy) / diag) : 0.0F;
    const float score = drive + stickiness * dNorm;
    const bool betterOcc = (drive + 0.02F < baseDrive) || (world + 0.02F < baseWorld);
    if (betterOcc && score < bestScore) {
      bestScore = score;
      best = c;
    }
    for (std::size_t k = 0; k < kDx.size(); ++k) {
      const int nxCell = cx + kDx[k];
      const int nyCell = cy + kDy[k];
      if (nxCell < 0 || nyCell < 0 || nxCell >= nx || nyCell >= ny) {
        continue;
      }
      const int nid = idx(nxCell, nyCell);
      if (vis[static_cast<std::size_t>(nid)] != 0U || blocked[static_cast<std::size_t>(nid)] != 0U) {
        continue;
      }
      if (k >= 4) {
        const int sideA = idx(cx + kDx[k], cy);
        const int sideB = idx(cx, cy + kDy[k]);
        if (blocked[static_cast<std::size_t>(sideA)] != 0U || blocked[static_cast<std::size_t>(sideB)] != 0U) {
          continue;
        }
      }
      vis[static_cast<std::size_t>(nid)] = 1U;
      q.push(nid);
    }
  }
  return best;
}

std::vector<xm::core::Vec2> smoothPathLineOfSight(const xm::core::Vec2& start, const std::vector<xm::core::Vec2>& path,
                                                  float petW, float petH, const std::vector<xm::core::Rect>& blockers) {
  if (path.empty()) {
    return {};
  }
  std::vector<xm::core::Vec2> out;
  out.reserve(path.size());
  xm::core::Vec2 cur = start;
  std::size_t i = 0;
  while (i < path.size()) {
    std::size_t best = i;
    for (std::size_t j = path.size(); j > i; --j) {
      const std::size_t idx = j - 1;
      if (canTraverseLine(cur, path[idx], petW, petH, blockers)) {
        best = idx;
        break;
      }
    }
    out.push_back(path[best]);
    cur = path[best];
    i = best + 1;
  }
  return out;
}

bool canTraverseAStar(const xm::core::Vec2& from, const xm::core::Vec2& to, int monitorW, int monitorH, float petW,
                      float petH, const std::vector<xm::core::Rect>& blockers) {
  return buildAStarPath(from, to, monitorW, monitorH, petW, petH, blockers).has_value();
}

std::optional<xm::core::Vec2> findNearestFreeAnchor(const xm::core::Vec2& anchor, int monitorW, int monitorH,
                                                    const std::vector<xm::core::Rect>& blockers) {
  constexpr float petW = 180.0F;
  constexpr float petH = 180.0F;
  if (monitorW <= 0 || monitorH <= 0) {
    return std::nullopt;
  }
  if (!intersectsAny(xm::core::fromCenter(anchor, petW, petH), blockers)) {
    return anchor;
  }

  constexpr float step = 40.0F;
  xm::core::Vec2 best{};
  bool found = false;
  float bestD2 = 1e30F;
  for (float y = petH * 0.5F; y <= static_cast<float>(monitorH) - petH * 0.5F; y += step) {
    for (float x = petW * 0.5F; x <= static_cast<float>(monitorW) - petW * 0.5F; x += step) {
      const xm::core::Vec2 c{x, y};
      if (intersectsAny(xm::core::fromCenter(c, petW, petH), blockers)) {
        continue;
      }
      const float dx = c.x - anchor.x;
      const float dy = c.y - anchor.y;
      const float d2 = dx * dx + dy * dy;
      if (!found || d2 < bestD2) {
        found = true;
        bestD2 = d2;
        best = c;
      }
    }
  }
  if (!found) {
    return std::nullopt;
  }
  return best;
}

xm::core::Vec2 moveTowards(const xm::core::Vec2& from, const xm::core::Vec2& to, float step) {
  const float dx = to.x - from.x;
  const float dy = to.y - from.y;
  const float d = std::sqrt(dx * dx + dy * dy);
  if (d <= step || d < 0.0001F) {
    return to;
  }
  const float t = step / d;
  return xm::core::Vec2{from.x + dx * t, from.y + dy * t};
}

std::optional<xm::core::Vec2> findLandingSpot(const xm::core::Vec2& anchor, int monitorW, int monitorH,
                                               const std::vector<xm::core::Rect>& driveOccluders,
                                               const std::vector<xm::core::Rect>& worldOccluders,
                                               const std::vector<xm::core::Rect>& sceneObstacles,
                                               const std::vector<xm::core::Rect>& navBlockers) {
  if (monitorW <= 0 || monitorH <= 0 || (driveOccluders.empty() && sceneObstacles.empty() && navBlockers.empty())) {
    return std::nullopt;
  }
  constexpr float petW = 180.0F;
  constexpr float petH = 180.0F;
  const float stepBase = envFloat("XM_LANDING_STEP", 36.0F, 18.0F, 120.0F);
  const bool anchorInScene = intersectsAny(xm::core::fromCenter(anchor, petW, petH), sceneObstacles);
  const float step = sceneObstacles.empty() ? stepBase : std::min(stepBase, 24.0F);

  const float occluderPadding = envFloat("XM_OCCLUDER_PADDING", 20.0F, 0.0F, 120.0F);
  const float stickiness = envFloat("XM_STICKINESS", 0.14F, 0.0F, 0.80F);
  std::vector<xm::core::Rect> effectiveDrive = driveOccluders;
  if (effectiveDrive.empty()) {
    // No floating/fullscreen pressure source: fallback to full world occlusion.
    effectiveDrive = worldOccluders;
  }
  // Scene obstacles are always part of drive pressure so local trap exits remain reachable.
  effectiveDrive.insert(effectiveDrive.end(), sceneObstacles.begin(), sceneObstacles.end());

  std::vector<xm::core::Rect> inflatedDrive;
  inflatedDrive.reserve(effectiveDrive.size());
  for (const auto& r : effectiveDrive) {
    inflatedDrive.push_back(xm::core::Rect{r.x - occluderPadding, r.y - occluderPadding, r.w + 2.0F * occluderPadding,
                                           r.h + 2.0F * occluderPadding});
  }
  std::vector<xm::core::Rect> inflatedWorld;
  inflatedWorld.reserve(worldOccluders.size());
  for (const auto& r : worldOccluders) {
    inflatedWorld.push_back(xm::core::Rect{r.x - occluderPadding, r.y - occluderPadding, r.w + 2.0F * occluderPadding,
                                           r.h + 2.0F * occluderPadding});
  }

  xm::core::OcclusionCalculator calc;
  const float diag = std::sqrt(static_cast<float>(monitorW * monitorW + monitorH * monitorH));
  const auto scoreFor = [&](float occ, float d2) {
    const float dNorm = diag > 1.0F ? (std::sqrt(d2) / diag) : 0.0F;
    return occ + stickiness * dNorm;
  };
  const auto corridorPenalty = [&](const xm::core::Vec2& c) {
    const xm::core::Rect sample = xm::core::fromCenter(c, petW, petH);
    const float leftGap = sample.x;
    const float topGap = sample.y;
    const float rightGap = static_cast<float>(monitorW) - (sample.x + sample.w);
    const float bottomGap = static_cast<float>(monitorH) - (sample.y + sample.h);
    const float minGap = std::min(std::min(leftGap, rightGap), std::min(topGap, bottomGap));
    if (minGap >= 100.0F) {
      return 0.0F;
    }
    return (100.0F - std::max(0.0F, minGap)) / 100.0F;
  };
  const float baseDrive = calc.occlusionRatio(xm::core::fromCenter(anchor, petW, petH), inflatedDrive);
  const float baseDriveScore = scoreFor(baseDrive, 0.0F);
  const float baseWorld = calc.occlusionRatio(xm::core::fromCenter(anchor, petW, petH), inflatedWorld);
  const float escapeBaseOcc = envFloat("XM_ESCAPE_BASE_OCC", 0.35F, 0.05F, 0.95F);
  if (baseDrive < escapeBaseOcc) {
    return std::nullopt;
  }
  const bool severeBlocked = baseDrive >= 0.90F;
  constexpr float minJump = 140.0F;
  const auto farEnough = [&](const xm::core::Vec2& c) {
    const float dx = c.x - anchor.x;
    const float dy = c.y - anchor.y;
    return (dx * dx + dy * dy) >= (minJump * minJump);
  };
  const auto isReachable = [&](const xm::core::Vec2& c) {
    return canTraverseLine(anchor, c, petW, petH, navBlockers) ||
           canTraverseAStar(anchor, c, monitorW, monitorH, petW, petH, navBlockers);
  };
  struct Candidate {
    xm::core::Vec2 pos;
    float score{1e30F};
    float occ{1.0F};
    float world{1.0F};
  };
  const auto pushCandidate = [](std::vector<Candidate>& v, Candidate c) {
    constexpr std::size_t kLimit = 24;
    v.push_back(c);
    std::sort(v.begin(), v.end(), [](const Candidate& a, const Candidate& b) { return a.score < b.score; });
    if (v.size() > kLimit) {
      v.resize(kLimit);
    }
  };

  // Priority order: blue (<=0.05) > light-green (<=0.15) > lowest IoU.
  std::vector<Candidate> blues;
  std::vector<Candidate> lows;
  std::vector<Candidate> fallbacks;

  for (float y = petH * 0.5F; y <= static_cast<float>(monitorH) - petH * 0.5F; y += step) {
    for (float x = petW * 0.5F; x <= static_cast<float>(monitorW) - petW * 0.5F; x += step) {
      const xm::core::Vec2 c{x, y};
      const auto candidateRect = xm::core::fromCenter(c, petW, petH);
      if (intersectsAny(candidateRect, navBlockers)) {
        continue;
      }
      const float r = calc.occlusionRatio(candidateRect, inflatedDrive);
      const float worldR = calc.occlusionRatio(candidateRect, inflatedWorld);
      const float dx = c.x - anchor.x;
      const float dy = c.y - anchor.y;
      const float d2 = dx * dx + dy * dy;
      const float clearance = 1.0F - worldR;
      const float score = scoreFor(r, d2) + corridorPenalty(c) * 0.03F - clearance * 0.10F;
      const Candidate cand{c, score, r, worldR};

      if (r <= 0.05F) {
        pushCandidate(blues, cand);
      } else if (r <= 0.15F) {
        pushCandidate(lows, cand);
      }
      pushCandidate(fallbacks, cand);
    }
  }

  for (const auto& c : blues) {
    const bool worldBetter = (baseWorld - c.world) >= 0.08F || c.world <= 0.15F;
    if (worldBetter && (severeBlocked || (farEnough(c.pos) && (baseDriveScore - c.score) >= 0.03F)) &&
        isReachable(c.pos)) {
      return c.pos;
    }
  }

  // No blue spot: if currently non-low occlusion, aggressively move to any low-occlusion area.
  for (const auto& c : lows) {
    if (baseDrive > 0.15F && ((baseWorld - c.world) >= 0.10F || c.world <= 0.15F) &&
        (severeBlocked || (farEnough(c.pos) && (baseDriveScore - c.score) >= 0.03F)) &&
        ((baseDrive - c.occ) >= 0.08F || baseDrive >= 0.90F) && isReachable(c.pos)) {
      return c.pos;
    }
  }

  // Final fallback: move when clearly better to avoid getting stuck in medium-high IoU.
  for (const auto& c : fallbacks) {
    if (((baseWorld - c.world) >= 0.12F || c.world <= 0.15F) &&
        (severeBlocked || (farEnough(c.pos) && (baseDriveScore - c.score) >= 0.04F)) &&
        ((baseDrive - c.occ) >= 0.15F || (baseDrive > 0.30F && c.occ < baseDrive)) && isReachable(c.pos)) {
      return c.pos;
    }
  }
  // Scene trap fallback: when inside/near custom obstacles, accept any reachable clearly-better point.
  if (!sceneObstacles.empty() && (anchorInScene || baseDrive >= 0.22F)) {
    for (const auto& c : fallbacks) {
      if (!isReachable(c.pos)) {
        continue;
      }
      if (c.occ + 0.02F < baseDrive || c.world + 0.02F < baseWorld) {
        return c.pos;
      }
    }
    if (const auto reachable = findBestReachableEscape(anchor, monitorW, monitorH, petW, petH, navBlockers,
                                                       inflatedDrive, inflatedWorld);
        reachable.has_value()) {
      return *reachable;
    }
  }
  // No valid landing spot: keep floating in place.
  return std::nullopt;
}

std::optional<xm::core::Vec2> findEmergencyFlyGoal(const xm::core::Vec2& anchor, int monitorW, int monitorH, float petW,
                                                   float petH, const std::vector<xm::core::Rect>& worldOccluders) {
  if (monitorW <= 0 || monitorH <= 0) {
    return std::nullopt;
  }
  xm::core::OcclusionCalculator calc;
  std::optional<xm::core::Vec2> best;
  float bestScore = std::numeric_limits<float>::infinity();
  const float diag = std::sqrt(static_cast<float>(monitorW * monitorW + monitorH * monitorH));
  const float step = envFloat("XM_FLY_SAMPLE_STEP", 140.0F, 80.0F, 280.0F);
  for (float y = petH * 0.5F; y <= static_cast<float>(monitorH) - petH * 0.5F; y += step) {
    for (float x = petW * 0.5F; x <= static_cast<float>(monitorW) - petW * 0.5F; x += step) {
      const xm::core::Vec2 c{x, y};
      const float occ = calc.occlusionRatio(xm::core::fromCenter(c, petW, petH), worldOccluders);
      const float dx = c.x - anchor.x;
      const float dy = c.y - anchor.y;
      const float dNorm = diag > 1.0F ? (std::sqrt(dx * dx + dy * dy) / diag) : 0.0F;
      // Prefer low occlusion and farther distance.
      const float score = occ - dNorm * 0.20F;
      if (!best.has_value() || score < bestScore) {
        best = c;
        bestScore = score;
      }
    }
  }
  return best;
}
}  // namespace

int main() {
  enum class EscapeMotion {
    None,
    Walk,
    Fly,
  };
  const bool runForever = envBool("XM_RUN_FOREVER", true) && !envBool("XM_RUN_ONCE", false);
  const bool forceDemoSnapshot = std::getenv("XM_FORCE_DEMO_SNAPSHOT") != nullptr;
  const char* pinMonitorEnv = std::getenv("XM_PET_PIN_MONITOR_ID");
  std::optional<int> fixedPinnedMonitor;
  if (pinMonitorEnv != nullptr) {
    fixedPinnedMonitor = std::atoi(pinMonitorEnv);
  }

  std::unique_ptr<xm::platform::hypr::IHyprSnapshotProvider> provider;
  if (std::getenv("HYPRLAND_INSTANCE_SIGNATURE") != nullptr) {
    provider = std::make_unique<xm::platform::hypr::HyprCtlSnapshotProvider>();
  } else {
    provider = std::make_unique<xm::platform::hypr::StubSnapshotProvider>();
  }
  xm::platform::hypr::HyprBridge bridge(*provider);
  xm::apps::shell_pet::WorldAdapter adapter;
  xm::apps::shell_pet::QuickShellExtension quick;
  xm::scene::SceneLayer scene;
  scene.loadFromEnv(std::getenv("XM_SCENE_OBJECTS"));

  xm::core::PetConfig petCfg;
  // In always-overlay mode, disable escape behavior to avoid auto-running to edges.
  petCfg.escapeRadius = 0.0F;
  xm::core::PetCore pet(petCfg);
  pet.setAnchor({260.0F, 260.0F});

  xm::render::Renderer renderer;
  if (!renderer.initialize()) {
    std::cerr << "renderer init failed\n";
    return 1;
  }

  std::cout << "shell_pet demo started (backend=" << renderer.backendName() << ")\n";
  std::cout << "quickshell extension: " << (quick.enabled() ? "enabled" : "disabled") << '\n';
  std::cout << "snapshot provider: "
            << (dynamic_cast<xm::platform::hypr::HyprCtlSnapshotProvider*>(provider.get()) != nullptr
                    ? "hyprctl"
                    : "stub")
            << '\n';
  std::cout << "run mode: " << (runForever ? "forever" : "bounded") << '\n';
  if (fixedPinnedMonitor.has_value()) {
    std::cout << "pet monitor pin: fixed id=" << *fixedPinnedMonitor << '\n';
  }
  if (!scene.objects().empty()) {
    std::cout << "scene objects: " << scene.objects().size()
              << " (from XM_SCENE_OBJECTS=x,y,w,h;...)\n";
  }

#ifdef XM_ENABLE_WAYLAND
  xm::platform::wayland::LayerShellRuntime layerRuntime;
  const bool layerOk = layerRuntime.initialize();
  std::cout << "layer-shell runtime: " << (layerOk ? "ready" : "disabled");
  if (layerOk) {
    std::cout << " (overlay=" << layerRuntime.overlayBackendName() << ")";
  }
  std::cout << '\n';
#endif

  int tick = 0;
  std::optional<int> draggedPinnedMonitor;
  std::int64_t lastEscapeMs = 0;
  std::int64_t lastSnapshotMs = 0;
  std::int64_t lastLoopMs = nowMs();
  const std::int64_t startupMs = lastLoopMs;
  const int escapeStartupGraceMs = envInt("XM_ESCAPE_STARTUP_GRACE_MS", 1800, 0, 10000);
  std::int64_t lastEscapeEvalMs = 0;
  const int escapeEvalIntervalMs = envInt("XM_ESCAPE_EVAL_MS", 180, 30, 2000);
  int blockedFrames = 0;
  int pathStallFrames = 0;
  xm::core::Vec2 lastNonSceneCollidingAnchor = pet.snapshot().anchor;
  xm::core::Vec2 lastPathAnchor = pet.snapshot().anchor;
  std::optional<std::uint64_t> lastEscapeSig;
  int escapeStableFrames = 0;
  std::vector<xm::core::Vec2> activePath;
  std::optional<xm::core::Vec2> activeEscapeGoal;
  float activePathSpeed = 0.0F;
  EscapeMotion lastEscapeVisual = EscapeMotion::None;
  std::int64_t lastEscapeVisualUntilMs = 0;
  const float pathStepPerTick = envFloat("XM_PATH_STEP_PX", 28.0F, 6.0F, 180.0F);
  const int pathLookahead = envInt("XM_PATH_LOOKAHEAD", 6, 1, 24);
  const int idleTickMs = envInt("XM_TICK_MS", 10, 2, 100);
  const int dragTickMs = envInt("XM_DRAG_TICK_MS", 4, 1, 50);
  bool userDragging = false;
  bool userPointerPressed = false;
  bool dragPinLoggedThisPress = false;
  EscapeMotion activeEscapeMotion = EscapeMotion::None;
  bool spawnSettled = false;
  while (runForever || tick < 36) {
    const auto loopNowMs = nowMs();
    const float dtMs = static_cast<float>(std::clamp<std::int64_t>(loopNowMs - lastLoopMs, 1, 60));
    const float dtScale = dtMs / 10.0F;
    lastLoopMs = loopNowMs;
    if (!runForever) {
      const auto line = (tick % 2 == 0) ? std::string("movewindow") : std::string("noop");
      if (!bridge.onSocket2Line(line)) {
        std::this_thread::sleep_for(50ms);
        ++tick;
        continue;
      }
    }

    const int snapshotBaseMs = envInt("XM_SNAPSHOT_MS", 120, 16, 5000);
    const int snapshotBusyMs = envInt("XM_SNAPSHOT_BUSY_MS", 260, 32, 5000);
    const bool busyInteraction = userDragging || userPointerPressed || !activePath.empty();
    const int snapshotMs = busyInteraction ? std::max(snapshotBaseMs, snapshotBusyMs) : snapshotBaseMs;
    static xm::platform::hypr::Snapshot cachedSnapshot;
    const auto nowTickMs = nowMs();
    const bool needRefresh = (lastSnapshotMs == 0) || ((nowTickMs - lastSnapshotMs) >= snapshotMs) || !runForever;
    if (needRefresh) {
      cachedSnapshot = bridge.refresh();
      lastSnapshotMs = nowTickMs;
    }
    auto snapshot = cachedSnapshot;
    snapshot.timestampMs = nowTickMs;
    if (forceDemoSnapshot || snapshot.clients.empty()) {
      snapshot = makeDemoSnapshot(tick);
    }

    int preferredMonitor = snapshot.activeMonitorId;
    if (fixedPinnedMonitor.has_value()) {
      preferredMonitor = *fixedPinnedMonitor;
    } else if (draggedPinnedMonitor.has_value()) {
      preferredMonitor = *draggedPinnedMonitor;
    }

    auto windowWorld = adapter.adapt(snapshot, preferredMonitor);
    auto world = windowWorld;
    const auto sceneColliders = scene.colliders();
    world.occluders.insert(world.occluders.end(), sceneColliders.begin(), sceneColliders.end());
    const auto navBlockers = world.occluders;
    const auto escapeOccluders = adapter.escapeOccluders(snapshot, preferredMonitor);
    const auto currentEscapeSig = escapeSignature(escapeOccluders);
    if (!lastEscapeSig.has_value() || *lastEscapeSig != currentEscapeSig) {
      lastEscapeSig = currentEscapeSig;
      escapeStableFrames = 0;
    } else {
      ++escapeStableFrames;
    }

    if (pet.consumeDragSignal()) {
      draggedPinnedMonitor = preferredMonitor;
      activePath.clear();
      activeEscapeGoal = std::nullopt;
      activePathSpeed = 0.0F;
      activeEscapeMotion = EscapeMotion::None;
      if (!dragPinLoggedThisPress) {
        std::cout << "pet monitor pin: dragged -> id=" << *draggedPinnedMonitor << '\n';
        dragPinLoggedThisPress = true;
      }
    }
    auto [monitorW, monitorH] = monitorSizeFor(snapshot, preferredMonitor);
    if (monitorW <= 0 || monitorH <= 0) {
      monitorW = std::max(1, snapshot.activeMonitorWidth);
      monitorH = std::max(1, snapshot.activeMonitorHeight);
    }
    if (!spawnSettled && !userDragging) {
      const bool inBlocked = intersectsAny(pet.petRect(), navBlockers);
      if (inBlocked) {
        if (const auto freeAnchor = findNearestFreeAnchor(pet.snapshot().anchor, monitorW, monitorH, navBlockers);
            freeAnchor.has_value()) {
          pet.setAnchor(*freeAnchor);
        }
      }
      spawnSettled = !intersectsAny(pet.petRect(), navBlockers);
    }
    if (!userDragging) {
      if (const auto freeAnchor = findNearestFreeAnchor(pet.snapshot().anchor, monitorW, monitorH, sceneColliders);
          freeAnchor.has_value()) {
        pet.setAnchor(*freeAnchor);
      }
    }
    bool pathInterrupted = false;
    if (!activePath.empty() && !userPointerPressed && !userDragging) {
      auto cur = pet.snapshot().anchor;
      const auto before = cur;
      while (!activePath.empty()) {
        std::size_t targetIdx = 0;
        if (activeEscapeMotion != EscapeMotion::Fly) {
          const int walkLookahead = envInt("XM_WALK_LOOKAHEAD", 2, 1, 8);
          const int effectiveLookahead = std::min(pathLookahead, walkLookahead);
          const std::size_t maxIdx =
              std::min(activePath.size() - 1, static_cast<std::size_t>(std::max(0, effectiveLookahead - 1)));
          for (std::size_t i = maxIdx + 1; i > 0; --i) {
            const std::size_t idx = i - 1;
            if (canTraverseLine(cur, activePath[idx], 180.0F, 180.0F, navBlockers)) {
              targetIdx = idx;
              break;
            }
          }
        }
        if (targetIdx > 0) {
          activePath.erase(activePath.begin(), activePath.begin() + static_cast<std::ptrdiff_t>(targetIdx));
        }
        const auto target = activePath.front();
        const float dx = target.x - cur.x;
        const float dy = target.y - cur.y;
        const float dist = std::sqrt(dx * dx + dy * dy);
        const float desiredStep = std::clamp(dist * 0.45F, 4.0F, pathStepPerTick) * std::clamp(dtScale, 0.6F, 2.4F);
        activePathSpeed = activePathSpeed * 0.70F + desiredStep * 0.30F;
        const float smoothStep =
            std::clamp(activePathSpeed, 4.0F * std::clamp(dtScale, 0.8F, 2.0F), pathStepPerTick * 2.6F);
        const auto next = moveTowards(cur, target, smoothStep);
        pet.setAnchor(next);
        cur = next;
        const float rdx = target.x - next.x;
        const float rdy = target.y - next.y;
        if ((rdx * rdx + rdy * rdy) <= (14.0F * 14.0F)) {
          activePath.erase(activePath.begin());
          continue;
        }
        break;
      }
      const auto after = pet.snapshot().anchor;
      const float movedDx = after.x - lastPathAnchor.x;
      const float movedDy = after.y - lastPathAnchor.y;
      const float moved2 = movedDx * movedDx + movedDy * movedDy;
      if (moved2 < 0.64F) {
        ++pathStallFrames;
      } else {
        pathStallFrames = 0;
      }
      lastPathAnchor = after;
      const float totalDx = after.x - before.x;
      const float totalDy = after.y - before.y;
      if ((totalDx * totalDx + totalDy * totalDy) < 1.0F) {
        ++pathStallFrames;
      }
      if (pathStallFrames >= 4) {
        if (activeEscapeMotion == EscapeMotion::Walk && envBool("XM_ALLOW_FLY_ESCAPE", true) &&
            activeEscapeGoal.has_value()) {
          activePath = {*activeEscapeGoal};
          activeEscapeMotion = EscapeMotion::Fly;
          lastEscapeVisual = EscapeMotion::Fly;
          lastEscapeVisualUntilMs = nowMs() + 560;
          activePathSpeed = 0.0F;
          pathStallFrames = 0;
        } else {
          activePath.clear();
          activeEscapeGoal = std::nullopt;
          activePathSpeed = 0.0F;
          activeEscapeMotion = EscapeMotion::None;
          pathInterrupted = true;
        }
        pathStallFrames = 0;
      }
    } else if (activePath.empty()) {
      activePathSpeed = 0.0F;
      pathStallFrames = 0;
      lastPathAnchor = pet.snapshot().anchor;
      activeEscapeMotion = EscapeMotion::None;
      activeEscapeGoal = std::nullopt;
    }

    if (!userDragging) {
      pet.update(world);
    }
    const float currentOcc = pet.snapshot().lastOcclusionRatio;
    if (currentOcc >= 0.60F) {
      ++blockedFrames;
    } else {
      blockedFrames = 0;
    }
    const auto now = nowMs();
    const bool severeBlockedNow = currentOcc >= 0.90F;
    const bool topologyStable = escapeStableFrames >= 2;
    const float monitorUnionBlock = envFloat("XM_MONITOR_UNION_BLOCK", 0.82F, 0.50F, 0.99F);
    float monitorOccRatio = 0.0F;
    if (monitorW > 0 && monitorH > 0 && !windowWorld.occluders.empty()) {
      xm::core::OcclusionCalculator calc;
      monitorOccRatio =
          calc.occlusionRatio(xm::core::Rect{0.0F, 0.0F, static_cast<float>(monitorW), static_cast<float>(monitorH)},
                              windowWorld.occluders);
    }
    const bool monitorMostlyOccupied = monitorOccRatio >= monitorUnionBlock;
    const bool hasSceneObstacles = !sceneColliders.empty();
    const bool sceneBlockedNow = intersectsAny(pet.petRect(), sceneColliders);
    const bool shouldTryEscape = !monitorMostlyOccupied && (severeBlockedNow || (blockedFrames >= 3 && topologyStable));
    const bool shouldTryEscapeWithScene =
        hasSceneObstacles ? (sceneBlockedNow || severeBlockedNow || currentOcc >= 0.06F || (blockedFrames >= 1 && topologyStable))
                          : shouldTryEscape;
    const bool startupGrace = (now - startupMs) < escapeStartupGraceMs;
    const int escapeCooldownMs = envInt("XM_ESCAPE_COOLDOWN_MS", 900, 80, 5000);
    if (shouldTryEscape && activePath.empty() && (now - lastEscapeMs) > (escapeCooldownMs * 2)) {
      lastEscapeMs = now - escapeCooldownMs;
    }
    if (pathInterrupted && (now - lastEscapeMs) >= 120) {
      lastEscapeMs = now - escapeCooldownMs;
    }
    const bool canEvalEscape = (lastEscapeEvalMs == 0) || ((now - lastEscapeEvalMs) >= escapeEvalIntervalMs);
    if (!startupGrace && spawnSettled && canEvalEscape && !userPointerPressed && !userDragging && activePath.empty() &&
        shouldTryEscapeWithScene && (now - lastEscapeMs) >= escapeCooldownMs) {
      lastEscapeEvalMs = now;
      if (const auto escaped =
              findLandingSpot(pet.snapshot().anchor, monitorW, monitorH, escapeOccluders, world.occluders, sceneColliders,
                              navBlockers);
          escaped.has_value()) {
        if (canTraverseLine(pet.snapshot().anchor, *escaped, 180.0F, 180.0F, navBlockers)) {
          activePath = {*escaped};
          activeEscapeGoal = *escaped;
          activeEscapeMotion = EscapeMotion::Walk;
          lastEscapeVisual = EscapeMotion::Walk;
          lastEscapeVisualUntilMs = now + 420;
          lastEscapeMs = now;
          blockedFrames = 0;
          lastPathAnchor = pet.snapshot().anchor;
          pathStallFrames = 0;
        } else if (auto path =
                       buildAStarPath(pet.snapshot().anchor, *escaped, monitorW, monitorH, 180.0F, 180.0F, navBlockers);
                   path.has_value() && !path->empty()) {
          activePath = smoothPathLineOfSight(pet.snapshot().anchor, *path, 180.0F, 180.0F, navBlockers);
          activeEscapeGoal = *escaped;
          activeEscapeMotion = EscapeMotion::Walk;
          lastEscapeVisual = EscapeMotion::Walk;
          lastEscapeVisualUntilMs = now + 420;
          lastEscapeMs = now;
          blockedFrames = 0;
          lastPathAnchor = pet.snapshot().anchor;
          pathStallFrames = 0;
        } else if (envBool("XM_ALLOW_FLY_ESCAPE", true)) {
          activePath = {*escaped};
          activeEscapeGoal = *escaped;
          activeEscapeMotion = EscapeMotion::Fly;
          lastEscapeVisual = EscapeMotion::Fly;
          lastEscapeVisualUntilMs = now + 560;
          lastEscapeMs = now;
          blockedFrames = 0;
          lastPathAnchor = pet.snapshot().anchor;
          pathStallFrames = 0;
        }
      } else if (envBool("XM_ALLOW_FLY_ESCAPE", true) && currentOcc >= 0.06F) {
        if (const auto flyGoal =
                findEmergencyFlyGoal(pet.snapshot().anchor, monitorW, monitorH, 180.0F, 180.0F, world.occluders);
            flyGoal.has_value()) {
          activePath = {*flyGoal};
          activeEscapeGoal = *flyGoal;
          activeEscapeMotion = EscapeMotion::Fly;
          lastEscapeVisual = EscapeMotion::Fly;
          lastEscapeVisualUntilMs = now + 560;
          lastEscapeMs = now;
          blockedFrames = 0;
          lastPathAnchor = pet.snapshot().anchor;
          pathStallFrames = 0;
        }
      }
    }
    pet.setAnchor(clampAnchor(pet.snapshot().anchor, monitorW, monitorH));
    if (!userDragging && activeEscapeMotion != EscapeMotion::Fly && intersectsAny(pet.petRect(), sceneColliders)) {
      if (activePath.empty()) {
        const auto freeFromCurrent = findNearestFreeAnchor(pet.snapshot().anchor, monitorW, monitorH, navBlockers);
        const auto freeFromLast = findNearestFreeAnchor(lastNonSceneCollidingAnchor, monitorW, monitorH, navBlockers);
        const auto freeAnchor = freeFromCurrent.has_value() ? freeFromCurrent : freeFromLast;
        if (freeAnchor.has_value()) {
          if (canTraverseLine(pet.snapshot().anchor, *freeAnchor, 180.0F, 180.0F, navBlockers)) {
            activePath = {*freeAnchor};
            activeEscapeGoal = *freeAnchor;
            activeEscapeMotion = EscapeMotion::Walk;
            lastEscapeVisual = EscapeMotion::Walk;
            lastEscapeVisualUntilMs = now + 420;
          } else if (auto path =
                         buildAStarPath(pet.snapshot().anchor, *freeAnchor, monitorW, monitorH, 180.0F, 180.0F,
                                        navBlockers);
                     path.has_value() && !path->empty()) {
            activePath = smoothPathLineOfSight(pet.snapshot().anchor, *path, 180.0F, 180.0F, navBlockers);
            activeEscapeGoal = *freeAnchor;
            activeEscapeMotion = EscapeMotion::Walk;
            lastEscapeVisual = EscapeMotion::Walk;
            lastEscapeVisualUntilMs = now + 420;
          } else if (envBool("XM_ALLOW_FLY_ESCAPE", true)) {
            activePath = {*freeAnchor};
            activeEscapeGoal = *freeAnchor;
            activeEscapeMotion = EscapeMotion::Fly;
            lastEscapeVisual = EscapeMotion::Fly;
            lastEscapeVisualUntilMs = now + 560;
          }
        }
      }
    } else {
      lastNonSceneCollidingAnchor = pet.snapshot().anchor;
    }
    pet.update(world);
    auto snap = pet.snapshot();
    const auto visualNow = nowMs();
    const EscapeMotion visualMotion =
        (visualNow <= lastEscapeVisualUntilMs) ? lastEscapeVisual : activeEscapeMotion;
    if (visualMotion == EscapeMotion::Walk) {
      snap.motionStyle = xm::core::MotionStyle::WalkEscape;
    } else if (visualMotion == EscapeMotion::Fly) {
      snap.motionStyle = xm::core::MotionStyle::FlyEscape;
    } else {
      snap.motionStyle = xm::core::MotionStyle::Idle;
    }
    const bool desktopVisible = snap.lastOcclusionRatio < 0.05F;
    // Product choice for now: pet is always rendered in overlay.
    snap.mode = xm::core::VisibilityMode::Overlay;
    renderer.draw(snap);
#ifdef XM_ENABLE_WAYLAND
    if (layerOk) {
      const auto frameSceneColliders = scene.colliders();
      layerRuntime.syncFromPet(snap, preferredMonitor, desktopVisible, monitorW, monitorH, frameSceneColliders);
      const auto interaction = layerRuntime.consumeInteraction();
      if (interaction.dragUpdated) {
        if (interaction.dragMonitorId >= 0) {
          draggedPinnedMonitor = interaction.dragMonitorId;
        }
        const int clampMonitorId = draggedPinnedMonitor.has_value() ? *draggedPinnedMonitor : preferredMonitor;
        const auto [dragMonitorW, dragMonitorH] = monitorSizeFor(snapshot, clampMonitorId);
        pet.onDrag(clampAnchor(interaction.draggedAnchor, dragMonitorW, dragMonitorH));
        activePath.clear();
        activePathSpeed = 0.0F;
        if (!draggedPinnedMonitor.has_value()) {
          draggedPinnedMonitor = preferredMonitor;
        }
      }
      if (interaction.scenePlace && interaction.sceneMonitorId == preferredMonitor) {
        const float objSize = envFloat("XM_SCENE_OBJ_SIZE", 180.0F, 40.0F, 520.0F);
        scene.addCentered(interaction.scenePoint, objSize, objSize);
      }
      if (interaction.sceneErase && interaction.sceneMonitorId == preferredMonitor) {
        (void)scene.removeAt(interaction.scenePoint);
      }
      if (interaction.leftClick) {
        (void)quick.triggerInteraction("left-click");
      }
      if (interaction.rightClick) {
        (void)quick.triggerInteraction("right-click");
      }
      userDragging = interaction.leftPressed;
      userPointerPressed = interaction.leftPressed || interaction.rightPressed;
      if (!interaction.leftPressed) {
        dragPinLoggedThisPress = false;
      }
    }
#endif
    int sleepMs = userDragging ? dragTickMs : idleTickMs;
    const int minLoopMs = envInt("XM_MIN_LOOP_MS", 10, 1, 40);
    sleepMs = std::max(sleepMs, minLoopMs);
    if (sleepMs > 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(sleepMs));
    } else {
      std::this_thread::yield();
    }
    ++tick;
  }

  return 0;
}
