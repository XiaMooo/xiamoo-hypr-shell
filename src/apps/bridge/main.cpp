#include <arpa/inet.h>

#include <array>
#include <chrono>
#include <cctype>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "xm/platform/hypr/hypr_bridge.h"

namespace {
volatile std::sig_atomic_t gStop = 0;

void onSigInt(int) { gStop = 1; }

std::int64_t nowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

int envInt(const char* key, int fallback, int minV, int maxV) {
  const char* raw = std::getenv(key);
  if (raw == nullptr) {
    return fallback;
  }
  try {
    const int v = std::stoi(raw);
    return std::max(minV, std::min(maxV, v));
  } catch (...) {
    return fallback;
  }
}

std::string envStr(const char* key, const char* fallback) {
  const char* raw = std::getenv(key);
  if (raw == nullptr || *raw == '\0') {
    return std::string(fallback);
  }
  return std::string(raw);
}

std::string defaultQuickshellStatePath() {
  const std::string xdgStateHome = envStr("XDG_STATE_HOME", "");
  if (!xdgStateHome.empty()) {
    return xdgStateHome + "/xm-hypr-shell/quickshell-state.json";
  }
  const std::string home = envStr("HOME", "");
  if (!home.empty()) {
    return home + "/.local/state/xm-hypr-shell/quickshell-state.json";
  }
  return "/tmp/xm-hypr-shell-quickshell-state.json";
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

std::string jsonEscape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 16);
  for (char c : s) {
    switch (c) {
      case '\\':
        out += "\\\\";
        break;
      case '"':
        out += "\\\"";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        out.push_back(c);
        break;
    }
  }
  return out;
}

struct PersistedPetState {
  bool hasX{false};
  bool hasY{false};
  double x{0.0};
  double y{0.0};
};

std::optional<double> extractJsonNumberAfterKey(const std::string& text, const std::string& key) {
  const std::string needle = "\"" + key + "\"";
  const auto keyPos = text.find(needle);
  if (keyPos == std::string::npos) {
    return std::nullopt;
  }
  const auto colonPos = text.find(':', keyPos + needle.size());
  if (colonPos == std::string::npos) {
    return std::nullopt;
  }
  std::size_t start = colonPos + 1;
  while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start])) != 0) {
    ++start;
  }
  if (start >= text.size()) {
    return std::nullopt;
  }
  std::size_t end = start;
  if (text[end] == '-' || text[end] == '+') {
    ++end;
  }
  bool sawDigit = false;
  while (end < text.size() && std::isdigit(static_cast<unsigned char>(text[end])) != 0) {
    sawDigit = true;
    ++end;
  }
  if (end < text.size() && text[end] == '.') {
    ++end;
    while (end < text.size() && std::isdigit(static_cast<unsigned char>(text[end])) != 0) {
      sawDigit = true;
      ++end;
    }
  }
  if (!sawDigit) {
    return std::nullopt;
  }
  try {
    return std::stod(text.substr(start, end - start));
  } catch (...) {
    return std::nullopt;
  }
}

PersistedPetState readPersistedPetState(const std::string& path) {
  PersistedPetState out;
  std::ifstream f(path, std::ios::binary);
  if (!f.is_open()) {
    return out;
  }
  const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (const auto x = extractJsonNumberAfterKey(text, "petGlobalX"); x.has_value()) {
    out.hasX = true;
    out.x = *x;
  }
  if (const auto y = extractJsonNumberAfterKey(text, "petGlobalY"); y.has_value()) {
    out.hasY = true;
    out.y = *y;
  }
  return out;
}

std::string snapshotToJson(const xm::platform::hypr::Snapshot& s, const PersistedPetState& persistedPet) {
  std::string out;
  out.reserve(8192);
  out += "{";
  out += "\"timestampMs\":" + std::to_string(s.timestampMs) + ",";
  out += "\"activeWorkspaceId\":" + std::to_string(s.activeWorkspaceId) + ",";
  out += "\"activeMonitorId\":" + std::to_string(s.activeMonitorId) + ",";
  out += "\"activeMonitorWidth\":" + std::to_string(s.activeMonitorWidth) + ",";
  out += "\"activeMonitorHeight\":" + std::to_string(s.activeMonitorHeight) + ",";
  out += "\"cursorX\":" + std::to_string(s.cursorX) + ",";
  out += "\"cursorY\":" + std::to_string(s.cursorY) + ",";

  out += "\"monitors\":[";
  for (std::size_t i = 0; i < s.monitors.size(); ++i) {
    const auto& m = s.monitors[i];
    if (i > 0) {
      out += ",";
    }
    out += "{";
    out += "\"id\":" + std::to_string(m.id) + ",";
    out += "\"name\":\"" + jsonEscape(m.name) + "\",";
    out += "\"activeWorkspaceId\":" + std::to_string(m.activeWorkspaceId) + ",";
    out += "\"x\":" + std::to_string(m.x) + ",";
    out += "\"y\":" + std::to_string(m.y) + ",";
    out += "\"width\":" + std::to_string(m.width) + ",";
    out += "\"height\":" + std::to_string(m.height) + ",";
    out += "\"transform\":" + std::to_string(m.transform) + ",";
    out += "\"scale\":" + std::to_string(m.scale) + ",";
    out += "\"focused\":" + std::string(m.focused ? "true" : "false");
    out += "}";
  }
  out += "],";

  out += "\"clients\":[";
  for (std::size_t i = 0; i < s.clients.size(); ++i) {
    const auto& c = s.clients[i];
    if (i > 0) {
      out += ",";
    }
    out += "{";
    out += "\"x\":" + std::to_string(c.rect.x) + ",";
    out += "\"y\":" + std::to_string(c.rect.y) + ",";
    out += "\"w\":" + std::to_string(c.rect.w) + ",";
    out += "\"h\":" + std::to_string(c.rect.h) + ",";
    out += "\"mapped\":" + std::string(c.mapped ? "true" : "false") + ",";
    out += "\"pinned\":" + std::string(c.pinned ? "true" : "false") + ",";
    out += "\"workspaceId\":" + std::to_string(c.workspaceId) + ",";
    out += "\"monitorId\":" + std::to_string(c.monitorId) + ",";
    out += "\"floating\":" + std::string(c.floating ? "true" : "false") + ",";
    out += "\"fullscreen\":" + std::string(c.fullscreen ? "true" : "false") + ",";
    out += "\"className\":\"" + jsonEscape(c.className) + "\"";
    out += "}";
  }
  out += "]";

  double petX = 260.0;
  double petY = 260.0;
  int petMonitorId = s.activeMonitorId;
  if (persistedPet.hasX && persistedPet.hasY) {
    petX = persistedPet.x;
    petY = persistedPet.y;
    for (const auto& m : s.monitors) {
      const double mx0 = static_cast<double>(m.x);
      const double my0 = static_cast<double>(m.y);
      const double mx1 = mx0 + static_cast<double>(m.width);
      const double my1 = my0 + static_cast<double>(m.height);
      if (petX >= mx0 && petX < mx1 && petY >= my0 && petY < my1) {
        petMonitorId = m.id;
        break;
      }
    }
  } else {
    for (const auto& m : s.monitors) {
      if (m.id == s.activeMonitorId) {
        petX = static_cast<double>(m.x) + static_cast<double>(m.width) * 0.5;
        petY = static_cast<double>(m.y) + static_cast<double>(m.height) * 0.5;
        petMonitorId = m.id;
        break;
      }
    }
  }
  out += ",\"pet\":{\"x\":" + std::to_string(petX) + ",\"y\":" + std::to_string(petY) + ",\"monitorId\":" +
         std::to_string(petMonitorId) + ",\"mode\":\"idle\"}";
  out += "}";
  return out;
}

bool writeTextFile(const std::string& path, const std::string& content) {
  std::error_code ec;
  const auto p = std::filesystem::path(path);
  if (p.has_parent_path()) {
    std::filesystem::create_directories(p.parent_path(), ec);
  }
  const std::string tmp = path + ".tmp." + std::to_string(static_cast<long long>(::getpid()));
  std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
  if (!f.is_open()) {
    return false;
  }
  f << content;
  f.flush();
  if (!static_cast<bool>(f)) {
    (void)std::filesystem::remove(tmp, ec);
    return false;
  }
  f.close();
  if (!std::filesystem::exists(tmp, ec)) {
    return false;
  }
  std::filesystem::rename(tmp, path, ec);
  if (ec) {
    (void)std::filesystem::remove(path, ec);
    ec.clear();
    std::filesystem::rename(tmp, path, ec);
  }
  if (ec) {
    (void)std::filesystem::remove(tmp, ec);
    return false;
  }
  return true;
}

bool setNonBlocking(int fd) {
  const int flags = ::fcntl(fd, F_GETFL, 0);
  if (flags < 0) {
    return false;
  }
  return ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

bool setCloseOnExec(int fd) {
  const int flags = ::fcntl(fd, F_GETFD, 0);
  if (flags < 0) {
    return false;
  }
  return ::fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == 0;
}

bool addEpoll(int epollFd, int fd, std::uint32_t events) {
  epoll_event ev{};
  ev.events = events;
  ev.data.fd = fd;
  return ::epoll_ctl(epollFd, EPOLL_CTL_ADD, fd, &ev) == 0;
}

void delEpoll(int epollFd, int fd) { (void)::epoll_ctl(epollFd, EPOLL_CTL_DEL, fd, nullptr); }

int makeUnixServer(const std::string& sockPath, int socketType) {
  const int fd = ::socket(AF_UNIX, socketType, 0);
  if (fd < 0) {
    return -1;
  }
  (void)setCloseOnExec(fd);
  (void)setNonBlocking(fd);

  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  if (sockPath.size() >= sizeof(addr.sun_path)) {
    ::close(fd);
    return -1;
  }
  std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sockPath.c_str());
  ::unlink(sockPath.c_str());
  if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
    ::close(fd);
    return -1;
  }
  if (::listen(fd, 32) < 0) {
    ::close(fd);
    return -1;
  }
  return fd;
}

int makeTcpServer(std::uint16_t port) {
  const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    return -1;
  }
  (void)setCloseOnExec(fd);
  (void)setNonBlocking(fd);

  int one = 1;
  (void)::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
    ::close(fd);
    return -1;
  }
  if (::listen(fd, 64) < 0) {
    ::close(fd);
    return -1;
  }
  return fd;
}

std::optional<std::string> hyprEventSocketPath() {
  const char* his = std::getenv("HYPRLAND_INSTANCE_SIGNATURE");
  if (his == nullptr || *his == '\0') {
    return std::nullopt;
  }
  const char* runtimeDir = std::getenv("XDG_RUNTIME_DIR");
  if (runtimeDir != nullptr && *runtimeDir != '\0') {
    return std::string(runtimeDir) + "/hypr/" + his + "/.socket2.sock";
  }
  return std::string("/run/user/") + std::to_string(::getuid()) + "/hypr/" + his + "/.socket2.sock";
}

int connectEventSocket(const std::string& sockPath) {
  const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd < 0) {
    return -1;
  }
  (void)setCloseOnExec(fd);

  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  if (sockPath.size() >= sizeof(addr.sun_path)) {
    ::close(fd);
    return -1;
  }
  std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sockPath.c_str());
  if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
    ::close(fd);
    return -1;
  }
  (void)setNonBlocking(fd);
  return fd;
}

std::string sseFrameFor(const std::string& json, std::uint64_t seq) {
  std::string out;
  out.reserve(json.size() + 64);
  out += "id: " + std::to_string(seq) + "\n";
  out += "event: snapshot\n";
  out += "data: ";
  out += json;
  out += "\n\n";
  return out;
}

enum class ClientKind {
  UnixSubscriber,
  UnixStreamSubscriber,
  HttpRequest,
  SseSubscriber,
};

struct ClientState {
  ClientKind kind{ClientKind::UnixSubscriber};
  std::string inBuffer;
  std::string outBuffer;
  bool closeAfterWrite{false};
};

bool sendAllPossible(int fd, ClientState& client) {
  while (!client.outBuffer.empty()) {
    const ssize_t n = ::send(fd, client.outBuffer.data(), client.outBuffer.size(), MSG_NOSIGNAL);
    if (n > 0) {
      client.outBuffer.erase(0, static_cast<std::size_t>(n));
      continue;
    }
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      return true;
    }
    return false;
  }
  return true;
}

void queueHttpResponse(ClientState& client, const std::string& status, const std::string& contentType, const std::string& body,
                       bool closeAfterWrite = true) {
  client.outBuffer.clear();
  client.outBuffer += "HTTP/1.1 " + status + "\r\n";
  client.outBuffer += "Content-Type: " + contentType + "\r\n";
  client.outBuffer += "Content-Length: " + std::to_string(body.size()) + "\r\n";
  client.outBuffer += "Cache-Control: no-cache\r\n";
  client.outBuffer += "Connection: close\r\n";
  client.outBuffer += "Access-Control-Allow-Origin: *\r\n";
  client.outBuffer += "\r\n";
  client.outBuffer += body;
  client.closeAfterWrite = closeAfterWrite;
}

std::string guessContentType(const std::string& path) {
  if (path == "/" || path == "/index.html") {
    return "text/html; charset=utf-8";
  }
  if (path == "/app.js") {
    return "application/javascript; charset=utf-8";
  }
  if (path == "/style.css") {
    return "text/css; charset=utf-8";
  }
  if (path == "/snapshot.json") {
    return "application/json; charset=utf-8";
  }
  return "text/plain; charset=utf-8";
}

bool loadStaticFile(const std::filesystem::path& root, const std::string& path, std::string& out) {
  std::filesystem::path rel;
  if (path == "/" || path.empty()) {
    rel = "index.html";
  } else {
    const std::string clean = (path.front() == '/') ? path.substr(1) : path;
    rel = clean;
  }
  if (rel.empty() || rel.string().find("..") != std::string::npos) {
    return false;
  }
  const auto full = root / rel;
  std::ifstream f(full, std::ios::binary);
  if (!f.is_open()) {
    return false;
  }
  out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  return true;
}
}  // namespace

int main() {
  std::signal(SIGINT, onSigInt);
  std::signal(SIGTERM, onSigInt);

  const int refreshMs = envInt("XM_BRIDGE_REFRESH_MS", 40, 16, 10000);
  const std::string outJson = envStr("XM_BRIDGE_JSON", "web-runtime/snapshot.json");
  const std::string quickshellStatePath = envStr("XM_QUICKSHELL_STATE", defaultQuickshellStatePath().c_str());
  const std::string unixSockPath = envStr("XM_BRIDGE_SOCKET", "/tmp/xm_hypr_shell_bridge.sock");
  const std::string unixStreamSockPath =
      envStr("XM_BRIDGE_STREAM_SOCKET", "/tmp/xm_hypr_shell_bridge_stream.sock");
  const bool unixSocketEnabled = envBool("XM_BRIDGE_SOCKET_ENABLED", true);
  const bool unixStreamSocketEnabled = envBool("XM_BRIDGE_STREAM_SOCKET_ENABLED", true);
  const bool writeJsonFile = envBool("XM_BRIDGE_JSON_ENABLED", true);
  const bool httpEnabled = envBool("XM_BRIDGE_HTTP_ENABLED", true);
  const std::uint16_t httpPort = static_cast<std::uint16_t>(envInt("XM_BRIDGE_HTTP_PORT", 8087, 1, 65535));

  std::unique_ptr<xm::platform::hypr::IHyprSnapshotProvider> provider;
  if (std::getenv("HYPRLAND_INSTANCE_SIGNATURE") != nullptr) {
    provider = std::make_unique<xm::platform::hypr::HyprCtlSnapshotProvider>();
  } else {
    provider = std::make_unique<xm::platform::hypr::StubSnapshotProvider>();
  }
  xm::platform::hypr::HyprBridge bridge(*provider);

  const int epollFd = ::epoll_create1(EPOLL_CLOEXEC);
  if (epollFd < 0) {
    std::perror("epoll_create1");
    return 1;
  }

  int unixListenFd = -1;
  if (unixSocketEnabled) {
    unixListenFd = makeUnixServer(unixSockPath, SOCK_SEQPACKET);
    if (unixListenFd >= 0) {
      (void)addEpoll(epollFd, unixListenFd, EPOLLIN);
      std::cout << "xm_bridge unix bus: " << unixSockPath << "\n";
    } else {
      std::cout << "xm_bridge unix bus: disabled (bind failed)\n";
    }
  }

  int unixStreamListenFd = -1;
  if (unixStreamSocketEnabled) {
    unixStreamListenFd = makeUnixServer(unixStreamSockPath, SOCK_STREAM);
    if (unixStreamListenFd >= 0) {
      (void)addEpoll(epollFd, unixStreamListenFd, EPOLLIN);
      std::cout << "xm_bridge unix stream: " << unixStreamSockPath << "\n";
    } else {
      std::cout << "xm_bridge unix stream: disabled (bind failed)\n";
    }
  }

  int httpListenFd = -1;
  const auto webRoot = std::filesystem::current_path() / "web-runtime";
  if (httpEnabled) {
    httpListenFd = makeTcpServer(httpPort);
    if (httpListenFd >= 0) {
      (void)addEpoll(epollFd, httpListenFd, EPOLLIN);
      std::cout << "xm_bridge http: http://127.0.0.1:" << httpPort << "\n";
    } else {
      std::cout << "xm_bridge http: disabled (bind failed)\n";
    }
  }

  if (writeJsonFile) {
    std::cout << "xm_bridge json mirror: " << outJson << "\n";
  } else {
    std::cout << "xm_bridge json mirror: disabled\n";
  }
  std::cout << "xm_bridge quickshell state: " << quickshellStatePath << "\n";

  const auto eventSockPath = hyprEventSocketPath();
  int eventFd = -1;
  std::int64_t lastReconnectMs = 0;
  std::string eventBuf;
  if (eventSockPath.has_value()) {
    eventFd = connectEventSocket(*eventSockPath);
    if (eventFd >= 0) {
      (void)addEpoll(epollFd, eventFd, EPOLLIN | EPOLLERR | EPOLLHUP);
    }
    std::cout << "xm_bridge mode: " << (eventFd >= 0 ? "socket2+keepalive" : "keepalive-only") << "\n";
  } else {
    std::cout << "xm_bridge mode: keepalive-only\n";
  }

  std::unordered_map<int, ClientState> clients;
  std::string latestJson;
  std::uint64_t snapshotSeq = 0;

  auto closeClient = [&](int fd) {
    delEpoll(epollFd, fd);
    ::close(fd);
    clients.erase(fd);
  };

  auto publishSnapshot = [&]() {
    const auto snap = bridge.refresh();
    const PersistedPetState persistedPet = readPersistedPetState(quickshellStatePath);
    latestJson = snapshotToJson(snap, persistedPet);
    ++snapshotSeq;
    if (writeJsonFile) {
      (void)writeTextFile(outJson, latestJson);
    }

    const std::string sseFrame = sseFrameFor(latestJson, snapshotSeq);
    std::vector<int> dead;
    for (auto& [fd, client] : clients) {
      if (client.kind == ClientKind::UnixSubscriber) {
        const ssize_t n = ::send(fd, latestJson.data(), latestJson.size(), MSG_NOSIGNAL);
        if (n != static_cast<ssize_t>(latestJson.size())) {
          dead.push_back(fd);
        }
        continue;
      }
      if (client.kind == ClientKind::UnixStreamSubscriber) {
        client.outBuffer = latestJson;
        client.outBuffer.push_back('\n');
        if (!sendAllPossible(fd, client)) {
          dead.push_back(fd);
          continue;
        }
        if (!client.outBuffer.empty()) {
          epoll_event mod{};
          mod.events = EPOLLIN | EPOLLOUT | EPOLLERR | EPOLLHUP;
          mod.data.fd = fd;
          (void)::epoll_ctl(epollFd, EPOLL_CTL_MOD, fd, &mod);
        }
        continue;
      }
      if (client.kind == ClientKind::SseSubscriber) {
        client.outBuffer = sseFrame;
        if (!sendAllPossible(fd, client)) {
          dead.push_back(fd);
          continue;
        }
        if (!client.outBuffer.empty()) {
          if (!addEpoll(epollFd, fd, EPOLLIN | EPOLLOUT | EPOLLERR | EPOLLHUP)) {
            epoll_event mod{};
            mod.events = EPOLLIN | EPOLLOUT | EPOLLERR | EPOLLHUP;
            mod.data.fd = fd;
            (void)::epoll_ctl(epollFd, EPOLL_CTL_MOD, fd, &mod);
          }
        }
      }
    }
    for (int fd : dead) {
      closeClient(fd);
    }
  };

  publishSnapshot();

  std::array<epoll_event, 32> events{};
  while (!gStop) {
    if (eventFd < 0 && eventSockPath.has_value()) {
      const auto now = nowMs();
      if (now - lastReconnectMs >= 1000) {
        lastReconnectMs = now;
        eventFd = connectEventSocket(*eventSockPath);
        if (eventFd >= 0) {
          (void)addEpoll(epollFd, eventFd, EPOLLIN | EPOLLERR | EPOLLHUP);
        }
      }
    }

    const int rc = ::epoll_wait(epollFd, events.data(), static_cast<int>(events.size()), refreshMs);
    bool needRefresh = (rc == 0);
    if (rc < 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }

    for (int i = 0; i < rc; ++i) {
      const int fd = events[static_cast<std::size_t>(i)].data.fd;
      const std::uint32_t ev = events[static_cast<std::size_t>(i)].events;

      if (fd == unixListenFd) {
        while (true) {
          const int cfd = ::accept4(unixListenFd, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
          if (cfd < 0) {
            break;
          }
          clients.emplace(cfd, ClientState{ClientKind::UnixSubscriber});
          (void)addEpoll(epollFd, cfd, EPOLLIN | EPOLLERR | EPOLLHUP);
          if (!latestJson.empty()) {
            const ssize_t n = ::send(cfd, latestJson.data(), latestJson.size(), MSG_NOSIGNAL);
            if (n != static_cast<ssize_t>(latestJson.size())) {
              closeClient(cfd);
            }
          }
        }
        continue;
      }

      if (fd == unixStreamListenFd) {
        while (true) {
          const int cfd = ::accept4(unixStreamListenFd, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
          if (cfd < 0) {
            break;
          }
          clients.emplace(cfd, ClientState{ClientKind::UnixStreamSubscriber});
          (void)addEpoll(epollFd, cfd, EPOLLIN | EPOLLERR | EPOLLHUP);
          if (!latestJson.empty()) {
            auto& client = clients.at(cfd);
            client.outBuffer = latestJson;
            client.outBuffer.push_back('\n');
            if (!sendAllPossible(cfd, client)) {
              closeClient(cfd);
              continue;
            }
            if (!client.outBuffer.empty()) {
              epoll_event mod{};
              mod.events = EPOLLIN | EPOLLOUT | EPOLLERR | EPOLLHUP;
              mod.data.fd = cfd;
              (void)::epoll_ctl(epollFd, EPOLL_CTL_MOD, cfd, &mod);
            }
          }
        }
        continue;
      }

      if (fd == httpListenFd) {
        while (true) {
          const int cfd = ::accept4(httpListenFd, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
          if (cfd < 0) {
            break;
          }
          clients.emplace(cfd, ClientState{ClientKind::HttpRequest});
          (void)addEpoll(epollFd, cfd, EPOLLIN | EPOLLERR | EPOLLHUP);
        }
        continue;
      }

      if (fd == eventFd) {
        if ((ev & (EPOLLERR | EPOLLHUP)) != 0U) {
          delEpoll(epollFd, eventFd);
          ::close(eventFd);
          eventFd = -1;
          eventBuf.clear();
          continue;
        }
        char buf[4096];
        while (true) {
          const ssize_t n = ::recv(eventFd, buf, sizeof(buf), 0);
          if (n > 0) {
            eventBuf.append(buf, static_cast<std::size_t>(n));
            continue;
          }
          if (n == 0) {
            delEpoll(epollFd, eventFd);
            ::close(eventFd);
            eventFd = -1;
            eventBuf.clear();
          }
          break;
        }

        std::size_t start = 0;
        while (true) {
          const auto nl = eventBuf.find('\n', start);
          if (nl == std::string::npos) {
            eventBuf.erase(0, start);
            break;
          }
          const std::string line = eventBuf.substr(start, nl - start);
          start = nl + 1;
          if (bridge.onSocket2Line(line)) {
            needRefresh = true;
          }
        }
        continue;
      }

      auto it = clients.find(fd);
      if (it == clients.end()) {
        continue;
      }
      ClientState& client = it->second;

      if ((ev & (EPOLLERR | EPOLLHUP)) != 0U) {
        closeClient(fd);
        continue;
      }

      if (client.kind == ClientKind::UnixSubscriber || client.kind == ClientKind::UnixStreamSubscriber ||
          client.kind == ClientKind::SseSubscriber) {
        if ((ev & EPOLLOUT) != 0U) {
          if (!sendAllPossible(fd, client)) {
            closeClient(fd);
            continue;
          }
          if (client.outBuffer.empty()) {
            epoll_event mod{};
            mod.events = EPOLLIN | EPOLLERR | EPOLLHUP;
            mod.data.fd = fd;
            (void)::epoll_ctl(epollFd, EPOLL_CTL_MOD, fd, &mod);
          }
        }
      }

      if (client.kind == ClientKind::UnixSubscriber) {
        char discard[256];
        const ssize_t n = ::recv(fd, discard, sizeof(discard), 0);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
          closeClient(fd);
        }
        continue;
      }

      if (client.kind == ClientKind::UnixStreamSubscriber) {
        char discard[256];
        const ssize_t n = ::recv(fd, discard, sizeof(discard), 0);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
          closeClient(fd);
        }
        continue;
      }

      if ((ev & EPOLLIN) != 0U) {
        char buf[4096];
        bool peerClosed = false;
        while (true) {
          const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
          if (n > 0) {
            client.inBuffer.append(buf, static_cast<std::size_t>(n));
            continue;
          }
          if (n == 0) {
            peerClosed = true;
          }
          break;
        }
        if (peerClosed) {
          closeClient(fd);
          continue;
        }
      }

      if (client.kind == ClientKind::HttpRequest) {
        const auto headerEnd = client.inBuffer.find("\r\n\r\n");
        if (headerEnd != std::string::npos) {
          const auto firstLineEnd = client.inBuffer.find("\r\n");
          const std::string requestLine = client.inBuffer.substr(0, firstLineEnd);
          const auto sp1 = requestLine.find(' ');
          const auto sp2 = requestLine.find(' ', sp1 == std::string::npos ? 0 : sp1 + 1);
          const std::string method = sp1 == std::string::npos ? std::string() : requestLine.substr(0, sp1);
          const std::string path =
              (sp1 == std::string::npos || sp2 == std::string::npos) ? std::string() : requestLine.substr(sp1 + 1, sp2 - sp1 - 1);

          if (method != "GET") {
            queueHttpResponse(client, "405 Method Not Allowed", "text/plain; charset=utf-8", "method not allowed\n");
          } else if (path == "/events") {
            client.kind = ClientKind::SseSubscriber;
            client.inBuffer.clear();
            client.outBuffer =
                "HTTP/1.1 200 OK\r\n"
                "Content-Type: text/event-stream\r\n"
                "Cache-Control: no-cache\r\n"
                "Connection: keep-alive\r\n"
                "Access-Control-Allow-Origin: *\r\n"
                "X-Accel-Buffering: no\r\n\r\n";
            client.outBuffer += sseFrameFor(latestJson, snapshotSeq);
            client.closeAfterWrite = false;
          } else if (path == "/snapshot.json") {
            queueHttpResponse(client, "200 OK", "application/json; charset=utf-8", latestJson);
          } else {
            std::string body;
            if (loadStaticFile(webRoot, path, body)) {
              queueHttpResponse(client, "200 OK", guessContentType(path), body);
            } else {
              queueHttpResponse(client, "404 Not Found", "text/plain; charset=utf-8", "not found\n");
            }
          }

          epoll_event mod{};
          mod.events = EPOLLOUT | EPOLLERR | EPOLLHUP;
          if (client.kind == ClientKind::SseSubscriber) {
            mod.events |= EPOLLIN;
          }
          mod.data.fd = fd;
          (void)::epoll_ctl(epollFd, EPOLL_CTL_MOD, fd, &mod);
        }
      }

      if ((ev & EPOLLOUT) != 0U) {
        if (!sendAllPossible(fd, client)) {
          closeClient(fd);
          continue;
        }
        if (client.outBuffer.empty()) {
          if (client.kind == ClientKind::SseSubscriber) {
            epoll_event mod{};
            mod.events = EPOLLIN | EPOLLERR | EPOLLHUP;
            mod.data.fd = fd;
            (void)::epoll_ctl(epollFd, EPOLL_CTL_MOD, fd, &mod);
          } else if (client.closeAfterWrite) {
            closeClient(fd);
          }
        }
      }
    }

    if (needRefresh) {
      publishSnapshot();
    }
  }

  for (const auto& [fd, _] : clients) {
    ::close(fd);
  }
  if (eventFd >= 0) {
    delEpoll(epollFd, eventFd);
    ::close(eventFd);
  }
  if (httpListenFd >= 0) {
    delEpoll(epollFd, httpListenFd);
    ::close(httpListenFd);
  }
  if (unixListenFd >= 0) {
    delEpoll(epollFd, unixListenFd);
    ::close(unixListenFd);
    ::unlink(unixSockPath.c_str());
  }
  ::close(epollFd);
  return 0;
}
