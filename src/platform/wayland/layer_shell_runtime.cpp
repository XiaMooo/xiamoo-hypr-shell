#include "xm/platform/wayland/layer_shell_runtime.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <linux/input-event-codes.h>
#include <linux/memfd.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifdef XM_ENABLE_GL
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <wayland-egl.h>
#endif

#include "wayland-client-protocol.h"
#include "wayland-client.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

namespace xm::platform::wayland {

namespace {

constexpr std::uint32_t kAnchorAll = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                                     ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;

int createMemFd(const char* name, std::size_t size) {
  const int fd = static_cast<int>(syscall(SYS_memfd_create, name, MFD_CLOEXEC));
  if (fd < 0) {
    return -1;
  }
  if (ftruncate(fd, static_cast<off_t>(size)) < 0) {
    close(fd);
    return -1;
  }
  return fd;
}

bool debugWayland() { return std::getenv("XM_DEBUG_WAYLAND") != nullptr; }
bool debugInput() { return std::getenv("XM_DEBUG_INPUT") != nullptr; }
bool visualDebug() { return std::getenv("XM_VISUAL_DEBUG") != nullptr; }
bool opaqueBackground() { return std::getenv("XM_BG_OPAQUE") != nullptr; }
bool sceneVisualEnabled() {
  const char* v = std::getenv("XM_SCENE_VISUAL");
  if (v == nullptr) {
    return true;
  }
  return std::strcmp(v, "0") != 0;
}

std::int64_t nowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

#ifdef XM_ENABLE_GL
bool glWanted() {
  const char* v = std::getenv("XM_FORCE_SHM");
  return v == nullptr || std::strcmp(v, "1") != 0;
}

GLuint compileShader(GLenum type, const char* src) {
  const GLuint shader = glCreateShader(type);
  glShaderSource(shader, 1, &src, nullptr);
  glCompileShader(shader);
  GLint ok = 0;
  glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
  if (ok == GL_FALSE) {
    glDeleteShader(shader);
    return 0;
  }
  return shader;
}

GLuint buildProgram() {
  static const char* kVs = R"(
attribute vec2 a_pos;
void main() {
  gl_Position = vec4(a_pos, 0.0, 1.0);
}
)";
  static const char* kFs = R"(
precision mediump float;
uniform vec4 u_color;
uniform vec2 u_center;
uniform vec2 u_radius;
uniform vec2 u_resolution;
void main() {
  vec2 p = gl_FragCoord.xy;
  vec2 d = (p - u_center) / u_radius;
  float inside = step(dot(d, d), 1.0);
  gl_FragColor = vec4(u_color.rgb, u_color.a * inside);
}
)";
  const GLuint vs = compileShader(GL_VERTEX_SHADER, kVs);
  const GLuint fs = compileShader(GL_FRAGMENT_SHADER, kFs);
  if (vs == 0 || fs == 0) {
    if (vs != 0) {
      glDeleteShader(vs);
    }
    if (fs != 0) {
      glDeleteShader(fs);
    }
    return 0;
  }
  const GLuint prog = glCreateProgram();
  glAttachShader(prog, vs);
  glAttachShader(prog, fs);
  glBindAttribLocation(prog, 0, "a_pos");
  glLinkProgram(prog);
  glDeleteShader(vs);
  glDeleteShader(fs);
  GLint ok = 0;
  glGetProgramiv(prog, GL_LINK_STATUS, &ok);
  if (ok == GL_FALSE) {
    glDeleteProgram(prog);
    return 0;
  }
  return prog;
}
#endif

zwlr_layer_shell_v1_layer pickBackgroundLayer() {
  const char* v = std::getenv("XM_BG_LAYER");
  if (!v) {
    return ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND;
  }
  if (std::strcmp(v, "bottom") == 0) {
    return ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM;
  }
  if (std::strcmp(v, "top") == 0) {
    return ZWLR_LAYER_SHELL_V1_LAYER_TOP;
  }
  return ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND;
}

std::uint64_t mixHash(std::uint64_t seed, std::uint64_t v) {
  seed ^= v + 0x9e3779b97f4a7c15ULL + (seed << 6U) + (seed >> 2U);
  return seed;
}

std::uint64_t sceneSignature(const std::vector<xm::core::Rect>& rects, int monitorIndex) {
  std::uint64_t h = 1469598103934665603ULL;
  h = mixHash(h, static_cast<std::uint64_t>(monitorIndex + 1));
  h = mixHash(h, static_cast<std::uint64_t>(rects.size()));
  for (const auto& r : rects) {
    const int qx = static_cast<int>(std::lround(r.x / 8.0F));
    const int qy = static_cast<int>(std::lround(r.y / 8.0F));
    const int qw = static_cast<int>(std::lround(r.w / 8.0F));
    const int qh = static_cast<int>(std::lround(r.h / 8.0F));
    const std::uint64_t packed = (static_cast<std::uint64_t>(qx & 0xFFFF) << 48U) |
                                 (static_cast<std::uint64_t>(qy & 0xFFFF) << 32U) |
                                 (static_cast<std::uint64_t>(qw & 0xFFFF) << 16U) |
                                 static_cast<std::uint64_t>(qh & 0xFFFF);
    h = mixHash(h, packed);
  }
  return h;
}

struct RuntimeRegistryData {
  wl_compositor** compositor;
  wl_seat** seat;
  wl_shm** shm;
  zwlr_layer_shell_v1** layerShell;
  std::vector<wl_output*>* outputs;
};

void registryGlobal(void* data, wl_registry* reg, std::uint32_t name, const char* interface, std::uint32_t version) {
  auto* d = static_cast<RuntimeRegistryData*>(data);

  if (std::strcmp(interface, wl_compositor_interface.name) == 0) {
    *d->compositor = static_cast<wl_compositor*>(wl_registry_bind(reg, name, &wl_compositor_interface, 4));
  } else if (std::strcmp(interface, wl_seat_interface.name) == 0) {
    const std::uint32_t bindVersion = version < 7 ? version : 7;
    *d->seat = static_cast<wl_seat*>(wl_registry_bind(reg, name, &wl_seat_interface, bindVersion));
  } else if (std::strcmp(interface, wl_shm_interface.name) == 0) {
    *d->shm = static_cast<wl_shm*>(wl_registry_bind(reg, name, &wl_shm_interface, 1));
  } else if (std::strcmp(interface, zwlr_layer_shell_v1_interface.name) == 0) {
    const std::uint32_t bindVersion = version < 4 ? version : 4;
    *d->layerShell = static_cast<zwlr_layer_shell_v1*>(
        wl_registry_bind(reg, name, &zwlr_layer_shell_v1_interface, bindVersion));
  } else if (std::strcmp(interface, wl_output_interface.name) == 0) {
    const std::uint32_t bindVersion = version < 2 ? version : 2;
    wl_output* out = static_cast<wl_output*>(wl_registry_bind(reg, name, &wl_output_interface, bindVersion));
    d->outputs->push_back(out);
  }
}

void registryGlobalRemove(void*, wl_registry*, std::uint32_t) {}

const wl_registry_listener kRegistryListener = {
    .global = registryGlobal,
    .global_remove = registryGlobalRemove,
};

void layerConfigure(void* data, zwlr_layer_surface_v1* surface, std::uint32_t serial, std::uint32_t width,
                    std::uint32_t height) {
  auto* layer = static_cast<LayerShellRuntime::Layer*>(data);
  zwlr_layer_surface_v1_ack_configure(surface, serial);
  if (width > 0) {
    layer->width = width;
  }
  if (height > 0) {
    layer->height = height;
  }
  layer->configured = true;
}

void layerClosed(void* data, zwlr_layer_surface_v1*) {
  auto* layer = static_cast<LayerShellRuntime::Layer*>(data);
  layer->configured = false;
  layer->visible = false;
}

const zwlr_layer_surface_v1_listener kLayerListener = {
    .configure = layerConfigure,
    .closed = layerClosed,
};

void bufferRelease(void* data, wl_buffer* buffer) {
  auto* b = static_cast<LayerShellRuntime::Buffer*>(data);
  if (b->buffer == buffer) {
    wl_buffer_destroy(b->buffer);
    b->buffer = nullptr;
  }
  if (b->data != nullptr) {
    munmap(b->data, static_cast<std::size_t>(b->size));
    b->data = nullptr;
  }
}

const wl_buffer_listener kBufferListener = {
    .release = bufferRelease,
};

const wl_callback_listener kFrameListener = {
    .done = [](void* data, wl_callback* cb, std::uint32_t time) {
      LayerShellRuntime::frameDone(data, cb, time);
    },
};

}  // namespace

LayerShellRuntime::LayerShellRuntime() = default;
LayerShellRuntime::~LayerShellRuntime() { shutdown(); }

bool LayerShellRuntime::initialize() {
  display_ = wl_display_connect(nullptr);
  if (!display_) {
    if (debugWayland()) {
      std::cerr << "[wayland] connect failed\n";
    }
    return false;
  }

  if (!initGlobals()) {
    if (debugWayland()) {
      std::cerr << "[wayland] missing globals compositor/shm/layer-shell/outputs\n";
    }
    shutdown();
    return false;
  }

  if (!initGl() && debugWayland()) {
    std::cerr << "[wayland] GL init unavailable, fallback to shm overlay\n";
  }

  if (!createLayers()) {
    if (debugWayland()) {
      std::cerr << "[wayland] failed creating monitor layers\n";
    }
    shutdown();
    return false;
  }

  if (!initInput() && debugWayland()) {
    std::cerr << "[wayland] pointer input unavailable\n";
  }

  redrawBackgrounds();
  for (int i = 0; i < static_cast<int>(overlays_.size()); ++i) {
    hideOverlay(i);
  }

  wl_display_flush(display_);
  isReady_ = true;
  return true;
}

void LayerShellRuntime::shutdown() {
  isReady_ = false;
  activeOverlayMonitor_ = -1;
  bgPainted_ = false;
  lastBgColor_ = 0xFFFFFFFFU;

  if (pointer_) {
    wl_pointer_destroy(pointer_);
    pointer_ = nullptr;
  }
  if (seat_) {
    wl_seat_destroy(seat_);
    seat_ = nullptr;
  }

  for (auto& l : overlays_) {
    destroyLayer(l);
  }
  overlays_.clear();

  for (auto& l : backgrounds_) {
    destroyLayer(l);
  }
  backgrounds_.clear();

  for (auto* out : outputs_) {
    if (out) {
      wl_output_destroy(out);
    }
  }
  outputs_.clear();

  if (layerShell_) {
    zwlr_layer_shell_v1_destroy(layerShell_);
    layerShell_ = nullptr;
  }
  if (shm_) {
    wl_shm_destroy(shm_);
    shm_ = nullptr;
  }
  if (compositor_) {
    wl_compositor_destroy(compositor_);
    compositor_ = nullptr;
  }
  if (registry_) {
    wl_registry_destroy(registry_);
    registry_ = nullptr;
  }
  shutdownGl();
  if (display_) {
    wl_display_disconnect(display_);
    display_ = nullptr;
  }
}

bool LayerShellRuntime::initGlobals() {
  registry_ = wl_display_get_registry(display_);
  RuntimeRegistryData data{&compositor_, &seat_, &shm_, &layerShell_, &outputs_};
  wl_registry_add_listener(registry_, &kRegistryListener, &data);

  if (wl_display_roundtrip(display_) < 0 || wl_display_roundtrip(display_) < 0) {
    return false;
  }

  return compositor_ != nullptr && shm_ != nullptr && layerShell_ != nullptr && !outputs_.empty();
}

bool LayerShellRuntime::initInput() {
  if (!seat_) {
    return false;
  }

  static const wl_seat_listener kSeatListener = {
      .capabilities = &LayerShellRuntime::seatCapabilities,
      .name = &LayerShellRuntime::seatName,
  };
  wl_seat_add_listener(seat_, &kSeatListener, this);

  // Pull initial seat capabilities so pointer can be created immediately when available.
  wl_display_roundtrip(display_);

  // Fallback: if compositor sent initial capabilities before listener registration,
  // grab pointer directly so interaction still works.
  if (pointer_ == nullptr) {
    pointer_ = wl_seat_get_pointer(seat_);
    if (pointer_ != nullptr && !pointerListenerInstalled_) {
      static const wl_pointer_listener kPointerListener = {
          .enter = &LayerShellRuntime::pointerEnter,
          .leave = &LayerShellRuntime::pointerLeave,
          .motion = &LayerShellRuntime::pointerMotion,
          .button = &LayerShellRuntime::pointerButton,
          .axis = &LayerShellRuntime::pointerAxis,
          .frame = &LayerShellRuntime::pointerFrame,
          .axis_source = &LayerShellRuntime::pointerAxisSource,
          .axis_stop = &LayerShellRuntime::pointerAxisStop,
          .axis_discrete = &LayerShellRuntime::pointerAxisDiscrete,
      };
      wl_pointer_add_listener(pointer_, &kPointerListener, this);
      pointerListenerInstalled_ = true;
      if (debugInput()) {
        std::cerr << "[input] pointer listener installed (fallback)\n";
      }
    }
  }
  return true;
}

bool LayerShellRuntime::createLayer(Layer& layer, wl_output* output, bool overlay) {
  layer.output = output;
  layer.surface = wl_compositor_create_surface(compositor_);
  if (!layer.surface) {
    return false;
  }

  layer.layerSurface = zwlr_layer_shell_v1_get_layer_surface(
      layerShell_, layer.surface, output,
      overlay ? ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY : pickBackgroundLayer(),
      overlay ? "xm-pet" : "xm-bg");
  if (!layer.layerSurface) {
    return false;
  }

  zwlr_layer_surface_v1_add_listener(layer.layerSurface, &kLayerListener, &layer);

  if (overlay) {
    zwlr_layer_surface_v1_set_anchor(layer.layerSurface, kAnchorAll);
    zwlr_layer_surface_v1_set_size(layer.layerSurface, 0, 0);
    zwlr_layer_surface_v1_set_margin(layer.layerSurface, 0, 0, 0, 0);
  } else {
    zwlr_layer_surface_v1_set_anchor(layer.layerSurface, kAnchorAll);
    zwlr_layer_surface_v1_set_size(layer.layerSurface, 0, 0);
  }
  zwlr_layer_surface_v1_set_keyboard_interactivity(layer.layerSurface, 0);

  wl_surface_commit(layer.surface);
  return true;
}

bool LayerShellRuntime::initGl() {
#ifdef XM_ENABLE_GL
  if (!glWanted() || !display_) {
    glEnabled_ = false;
    return false;
  }
  auto* dpy = eglGetDisplay(reinterpret_cast<EGLNativeDisplayType>(display_));
  if (dpy == EGL_NO_DISPLAY) {
    glEnabled_ = false;
    return false;
  }
  EGLint major = 0;
  EGLint minor = 0;
  if (eglInitialize(dpy, &major, &minor) != EGL_TRUE) {
    glEnabled_ = false;
    return false;
  }
  static const EGLint cfgAttrs[] = {
      EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
      EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
  EGLConfig config = nullptr;
  EGLint numCfg = 0;
  if (eglChooseConfig(dpy, cfgAttrs, &config, 1, &numCfg) != EGL_TRUE || numCfg <= 0) {
    eglTerminate(dpy);
    glEnabled_ = false;
    return false;
  }
  if (eglBindAPI(EGL_OPENGL_ES_API) != EGL_TRUE) {
    eglTerminate(dpy);
    glEnabled_ = false;
    return false;
  }
  static const EGLint ctxAttrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
  EGLContext ctx = eglCreateContext(dpy, config, EGL_NO_CONTEXT, ctxAttrs);
  if (ctx == EGL_NO_CONTEXT) {
    eglTerminate(dpy);
    glEnabled_ = false;
    return false;
  }
  eglDisplay_ = reinterpret_cast<void*>(dpy);
  eglContext_ = reinterpret_cast<void*>(ctx);
  eglConfig_ = reinterpret_cast<void*>(config);
  glEnabled_ = true;
  return true;
#else
  glEnabled_ = false;
  return false;
#endif
}

void LayerShellRuntime::shutdownGl() {
#ifdef XM_ENABLE_GL
  if (!glEnabled_) {
    return;
  }
  auto* dpy = reinterpret_cast<EGLDisplay>(eglDisplay_);
  if (glProgram_ != 0U) {
    glDeleteProgram(glProgram_);
    glProgram_ = 0;
  }
  if (eglContext_ != nullptr && dpy != EGL_NO_DISPLAY) {
    eglDestroyContext(dpy, reinterpret_cast<EGLContext>(eglContext_));
  }
  if (dpy != EGL_NO_DISPLAY) {
    eglTerminate(dpy);
  }
#endif
  glEnabled_ = false;
  eglDisplay_ = nullptr;
  eglContext_ = nullptr;
  eglConfig_ = nullptr;
  glAttrPos_ = -1;
  glUniColor_ = -1;
  glUniCenter_ = -1;
  glUniRadius_ = -1;
  glUniResolution_ = -1;
}

bool LayerShellRuntime::ensureGlLayerSurface(Layer& layer) {
#ifdef XM_ENABLE_GL
  if (!glEnabled_ || !layer.surface || layer.width == 0 || layer.height == 0) {
    return false;
  }
  auto* dpy = reinterpret_cast<EGLDisplay>(eglDisplay_);
  if (dpy == EGL_NO_DISPLAY) {
    return false;
  }
  if (layer.eglWindow == nullptr) {
    layer.eglWindow =
        reinterpret_cast<void*>(wl_egl_window_create(layer.surface, static_cast<int>(layer.width), static_cast<int>(layer.height)));
    if (layer.eglWindow == nullptr) {
      return false;
    }
  } else {
    wl_egl_window_resize(reinterpret_cast<wl_egl_window*>(layer.eglWindow), static_cast<int>(layer.width),
                         static_cast<int>(layer.height), 0, 0);
  }
  if (layer.eglSurface == nullptr) {
    auto* cfg = reinterpret_cast<EGLConfig>(eglConfig_);
    const EGLSurface surf = eglCreateWindowSurface(dpy, cfg, reinterpret_cast<EGLNativeWindowType>(layer.eglWindow), nullptr);
    if (surf == EGL_NO_SURFACE) {
      if (layer.eglWindow != nullptr) {
        wl_egl_window_destroy(reinterpret_cast<wl_egl_window*>(layer.eglWindow));
        layer.eglWindow = nullptr;
      }
      return false;
    }
    layer.eglSurface = reinterpret_cast<void*>(surf);
  }
  return true;
#else
  (void)layer;
  return false;
#endif
}

bool LayerShellRuntime::createLayers() {
  backgrounds_.resize(outputs_.size());
  overlays_.resize(outputs_.size());
  overlayLeft_.assign(outputs_.size(), 0);
  overlayTop_.assign(outputs_.size(), 0);
  overlayPrevX0_.assign(outputs_.size(), 0);
  overlayPrevY0_.assign(outputs_.size(), 0);
  overlayPrevX1_.assign(outputs_.size(), 0);
  overlayPrevY1_.assign(outputs_.size(), 0);
  overlayPrevValid_.assign(outputs_.size(), 0);
  overlayBufferCleared_.assign(outputs_.size(), 0);

  for (std::size_t i = 0; i < outputs_.size(); ++i) {
    if (!createLayer(backgrounds_[i], outputs_[i], false)) {
      return false;
    }
    if (!createLayer(overlays_[i], outputs_[i], true)) {
      return false;
    }
  }

  for (int iter = 0; iter < 64; ++iter) {
    bool allConfigured = true;
    for (const auto& l : backgrounds_) {
      allConfigured = allConfigured && l.configured;
    }
    for (const auto& l : overlays_) {
      allConfigured = allConfigured && l.configured;
    }
    if (allConfigured) {
      return true;
    }
    if (wl_display_dispatch(display_) < 0) {
      return false;
    }
  }

  return false;
}

void LayerShellRuntime::destroyLayer(Layer& layer) {
  if (layer.frameCallback) {
    wl_callback_destroy(layer.frameCallback);
    layer.frameCallback = nullptr;
  }
  layer.frameReady = true;
  layer.lastFrameRequestMs = 0;
#ifdef XM_ENABLE_GL
  if (layer.eglSurface != nullptr && eglDisplay_ != nullptr) {
    eglDestroySurface(reinterpret_cast<EGLDisplay>(eglDisplay_), reinterpret_cast<EGLSurface>(layer.eglSurface));
    layer.eglSurface = nullptr;
  }
  if (layer.eglWindow != nullptr) {
    wl_egl_window_destroy(reinterpret_cast<wl_egl_window*>(layer.eglWindow));
    layer.eglWindow = nullptr;
  }
#endif
  if (layer.buf.buffer) {
    wl_buffer_destroy(layer.buf.buffer);
    layer.buf.buffer = nullptr;
  }
  if (layer.buf.data) {
    munmap(layer.buf.data, static_cast<std::size_t>(layer.buf.size));
    layer.buf.data = nullptr;
  }
  if (layer.layerSurface) {
    zwlr_layer_surface_v1_destroy(layer.layerSurface);
    layer.layerSurface = nullptr;
  }
  if (layer.surface) {
    wl_surface_destroy(layer.surface);
    layer.surface = nullptr;
  }
  layer.visible = false;
}

void LayerShellRuntime::ensureBuffer(Layer& layer) {
  if (!layer.configured || layer.width == 0 || layer.height == 0) {
    return;
  }

  const int width = static_cast<int>(layer.width);
  const int height = static_cast<int>(layer.height);
  const int stride = width * 4;
  const int size = stride * height;

  if (layer.buf.buffer && layer.buf.width == width && layer.buf.height == height) {
    return;
  }

  if (layer.buf.buffer) {
    wl_buffer_destroy(layer.buf.buffer);
    layer.buf.buffer = nullptr;
  }
  if (layer.buf.data) {
    munmap(layer.buf.data, static_cast<std::size_t>(layer.buf.size));
    layer.buf.data = nullptr;
  }

  const int fd = createMemFd("xm-layer", static_cast<std::size_t>(size));
  if (fd < 0) {
    return;
  }

  void* data = mmap(nullptr, static_cast<std::size_t>(size), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (data == MAP_FAILED) {
    close(fd);
    return;
  }

  wl_shm_pool* pool = wl_shm_create_pool(shm_, fd, size);
  if (!pool) {
    munmap(data, static_cast<std::size_t>(size));
    close(fd);
    return;
  }

  wl_buffer* buffer = wl_shm_pool_create_buffer(pool, 0, width, height, stride, WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  close(fd);
  if (!buffer) {
    munmap(data, static_cast<std::size_t>(size));
    return;
  }

  layer.buf.data = data;
  layer.buf.buffer = buffer;
  layer.buf.width = width;
  layer.buf.height = height;
  layer.buf.stride = stride;
  layer.buf.size = size;
  wl_buffer_add_listener(buffer, &kBufferListener, &layer.buf);
}

void LayerShellRuntime::fillBuffer(Layer& layer, std::uint32_t argb) {
  ensureBuffer(layer);
  if (!layer.buf.data || !layer.buf.buffer) {
    return;
  }

  auto* px = static_cast<std::uint32_t*>(layer.buf.data);
  const int n = layer.buf.width * layer.buf.height;
  for (int i = 0; i < n; ++i) {
    px[i] = argb;
  }

  wl_surface_attach(layer.surface, layer.buf.buffer, 0, 0);
  wl_surface_damage_buffer(layer.surface, 0, 0, layer.buf.width, layer.buf.height);
  wl_surface_commit(layer.surface);
  layer.visible = true;
}

xm::core::Vec2 LayerShellRuntime::clampAnchorForMonitor(const xm::core::Vec2& anchor, int monitorWidth,
                                                        int monitorHeight) const {
  constexpr float petW = 180.0F;
  constexpr float petH = 180.0F;
  xm::core::Vec2 c = anchor;
  if (monitorWidth > 0) {
    c.x = std::clamp(c.x, petW * 0.5F, static_cast<float>(monitorWidth) - petW * 0.5F);
  }
  if (monitorHeight > 0) {
    c.y = std::clamp(c.y, petH * 0.5F, static_cast<float>(monitorHeight) - petH * 0.5F);
  }
  return c;
}

void LayerShellRuntime::redrawBackgrounds() {
  std::uint32_t color = 0x00000000U;
  if (opaqueBackground()) {
    color = 0xFF202A38U;
  } else if (visualDebug()) {
    color = 0x80333355U;
  }
  const std::uint64_t sig = sceneSignature(sceneColliders_, activeOverlayMonitor_);
  if (bgPainted_ && color == lastBgColor_ && sig == lastBgSceneSig_) {
    return;
  }

  for (std::size_t i = 0; i < backgrounds_.size(); ++i) {
    auto& bg = backgrounds_[i];
    ensureBuffer(bg);
    if (!bg.buf.data || !bg.buf.buffer) {
      continue;
    }

    auto* px = static_cast<std::uint32_t*>(bg.buf.data);
    const int w = bg.buf.width;
    const int h = bg.buf.height;
    for (int p = 0; p < w * h; ++p) {
      px[p] = color;
    }

    if (sceneVisualEnabled() && (activeOverlayMonitor_ < 0 || activeOverlayMonitor_ == static_cast<int>(i))) {
      const std::uint32_t border = 0xCC7CE7FFU;
      const std::uint32_t fill = 0x663FAAD9U;
      for (const auto& r : sceneColliders_) {
        int x0 = std::max(0, static_cast<int>(std::floor(r.x)));
        int y0 = std::max(0, static_cast<int>(std::floor(r.y)));
        int x1 = std::min(w, static_cast<int>(std::ceil(r.x + r.w)));
        int y1 = std::min(h, static_cast<int>(std::ceil(r.y + r.h)));
        if (x1 <= x0 || y1 <= y0) {
          continue;
        }
        for (int y = y0; y < y1; ++y) {
          for (int x = x0; x < x1; ++x) {
            const bool isBorder = (x == x0 || x == x1 - 1 || y == y0 || y == y1 - 1);
            px[y * w + x] = isBorder ? border : fill;
          }
        }
      }
    }

    wl_surface_attach(bg.surface, bg.buf.buffer, 0, 0);
    wl_surface_damage_buffer(bg.surface, 0, 0, w, h);
    wl_surface_commit(bg.surface);
    bg.visible = true;
  }
  lastBgColor_ = color;
  lastBgSceneSig_ = sig;
  bgPainted_ = true;
}

bool LayerShellRuntime::redrawOverlayGl(Layer& ov, bool isDesktopVisible) {
#ifdef XM_ENABLE_GL
  if (!ensureGlLayerSurface(ov)) {
    glEnabled_ = false;
    return false;
  }
  auto* dpy = reinterpret_cast<EGLDisplay>(eglDisplay_);
  auto* ctx = reinterpret_cast<EGLContext>(eglContext_);
  auto* surf = reinterpret_cast<EGLSurface>(ov.eglSurface);
  if (dpy == EGL_NO_DISPLAY || ctx == EGL_NO_CONTEXT || surf == EGL_NO_SURFACE) {
    glEnabled_ = false;
    return false;
  }
  if (eglMakeCurrent(dpy, surf, surf, ctx) != EGL_TRUE) {
    glEnabled_ = false;
    return false;
  }
  if (glProgram_ == 0U) {
    glProgram_ = buildProgram();
    if (glProgram_ == 0U) {
      glEnabled_ = false;
      return false;
    }
    glAttrPos_ = glGetAttribLocation(glProgram_, "a_pos");
    glUniColor_ = glGetUniformLocation(glProgram_, "u_color");
    glUniCenter_ = glGetUniformLocation(glProgram_, "u_center");
    glUniRadius_ = glGetUniformLocation(glProgram_, "u_radius");
    glUniResolution_ = glGetUniformLocation(glProgram_, "u_resolution");
    if (glAttrPos_ < 0 || glUniColor_ < 0 || glUniCenter_ < 0 || glUniRadius_ < 0) {
      glDeleteProgram(glProgram_);
      glProgram_ = 0;
      glEnabled_ = false;
      return false;
    }
  }

  std::uint32_t color = isDesktopVisible ? 0xCC22BBDD : 0xCC33CC66U;
  if (altStyle_) {
    color = 0xCCCC33AAU;
  }
  if (rightPressed_) {
    color = 0xCCFF8844U;
  } else if (leftPressed_) {
    color = 0xCCFFD166U;
  } else if (interaction_.hover) {
    color = isDesktopVisible ? 0xCC4A8DFFU : 0xCC55EE66U;
  }

  float rx = interaction_.hover ? 74.0F : 66.0F;
  float ry = interaction_.hover ? 58.0F : 66.0F;
  if (leftPressed_) {
    ry = 52.0F;
  }

  const float a = static_cast<float>((color >> 24U) & 0xFFU) / 255.0F;
  const float r = static_cast<float>((color >> 16U) & 0xFFU) / 255.0F;
  const float g = static_cast<float>((color >> 8U) & 0xFFU) / 255.0F;
  const float b = static_cast<float>(color & 0xFFU) / 255.0F;

  glViewport(0, 0, static_cast<GLsizei>(ov.width), static_cast<GLsizei>(ov.height));
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glClearColor(0.0F, 0.0F, 0.0F, 0.0F);
  glClear(GL_COLOR_BUFFER_BIT);

  glUseProgram(glProgram_);
  glUniform4f(glUniColor_, r, g, b, a);
  glUniform2f(glUniCenter_, currentAnchor_.x, static_cast<float>(ov.height) - currentAnchor_.y);
  glUniform2f(glUniRadius_, rx, ry);
  glUniform2f(glUniResolution_, static_cast<float>(ov.width), static_cast<float>(ov.height));

  static const GLfloat quad[8] = {-1.0F, -1.0F, 1.0F, -1.0F, -1.0F, 1.0F, 1.0F, 1.0F};
  glEnableVertexAttribArray(static_cast<GLuint>(glAttrPos_));
  glVertexAttribPointer(static_cast<GLuint>(glAttrPos_), 2, GL_FLOAT, GL_FALSE, 0, quad);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  glDisableVertexAttribArray(static_cast<GLuint>(glAttrPos_));

  if (eglSwapBuffers(dpy, surf) != EGL_TRUE) {
    glEnabled_ = false;
    return false;
  }
  if (ov.frameCallback == nullptr) {
    ov.frameCallback = wl_surface_frame(ov.surface);
    if (ov.frameCallback != nullptr) {
      wl_callback_add_listener(ov.frameCallback, &kFrameListener, this);
      ov.frameReady = false;
      ov.lastFrameRequestMs = nowMs();
    }
  }
  ov.visible = true;
  return true;
#else
  (void)ov;
  (void)isDesktopVisible;
  return false;
#endif
}

void LayerShellRuntime::redrawOverlay(int monitorIndex, const xm::core::PetSnapshot& pet, bool isDesktopVisible,
                                      int monitorWidth, int monitorHeight) {
  if (monitorIndex < 0 || monitorIndex >= static_cast<int>(overlays_.size())) {
    return;
  }
  auto& ov = overlays_[static_cast<std::size_t>(monitorIndex)];
  if (!ov.configured) {
    return;
  }
  if (!ov.frameReady) {
    const auto now = nowMs();
    if ((now - ov.lastFrameRequestMs) < 33) {
      return;
    }
    if (ov.frameCallback != nullptr) {
      wl_callback_destroy(ov.frameCallback);
      ov.frameCallback = nullptr;
    }
    ov.frameReady = true;
  }
  const int viewportW = monitorWidth > 0 ? monitorWidth : static_cast<int>(ov.width);
  const int viewportH = monitorHeight > 0 ? monitorHeight : static_cast<int>(ov.height);
  currentAnchor_ = clampAnchorForMonitor(pet.anchor, viewportW, viewportH);
  if (monitorIndex >= 0 && monitorIndex < static_cast<int>(overlayLeft_.size())) {
    overlayLeft_[static_cast<std::size_t>(monitorIndex)] = 0;
    overlayTop_[static_cast<std::size_t>(monitorIndex)] = 0;
  }
  wl_region* inputRegion = wl_compositor_create_region(compositor_);
  if (inputRegion) {
    if (dragging_) {
      wl_region_add(inputRegion, 0, 0, viewportW, viewportH);
    } else {
      const int x0 = std::clamp(static_cast<int>(currentAnchor_.x - 110.0F), 0, std::max(0, viewportW - 1));
      const int y0 = std::clamp(static_cast<int>(currentAnchor_.y - 110.0F), 0, std::max(0, viewportH - 1));
      const int w0 = std::min(220, std::max(1, viewportW - x0));
      const int h0 = std::min(220, std::max(1, viewportH - y0));
      wl_region_add(inputRegion, x0, y0, w0, h0);
    }
    wl_surface_set_input_region(ov.surface, inputRegion);
    wl_region_destroy(inputRegion);
  }

  if (glEnabled_ && redrawOverlayGl(ov, isDesktopVisible)) {
    return;
  }

  ensureBuffer(ov);
  if (!ov.buf.data || !ov.buf.buffer) {
    return;
  }

  auto* px = static_cast<std::uint32_t*>(ov.buf.data);
  const int w = ov.buf.width;
  const int h = ov.buf.height;
  if (monitorIndex >= 0 && monitorIndex < static_cast<int>(overlayBufferCleared_.size()) &&
      overlayBufferCleared_[static_cast<std::size_t>(monitorIndex)] == 0U) {
    for (int i = 0; i < w * h; ++i) {
      px[i] = 0x00000000U;
    }
    overlayBufferCleared_[static_cast<std::size_t>(monitorIndex)] = 1U;
  }

  const bool escapingWalk = pet.motionStyle == xm::core::MotionStyle::WalkEscape;
  const bool escapingFly = pet.motionStyle == xm::core::MotionStyle::FlyEscape;
  std::uint32_t color = isDesktopVisible ? 0xCC22BBDD : 0xCC33CC66U;
  if (pet.motionStyle == xm::core::MotionStyle::WalkEscape) {
    color = 0xCCD4E157U;  // walk escape: lime/yellow
  } else if (pet.motionStyle == xm::core::MotionStyle::FlyEscape) {
    color = 0xCCFF77CCU;  // fly escape: pink/magenta
  }
  if (altStyle_) {
    color = 0xCCCC33AAU;
  }
  if (rightPressed_) {
    color = 0xCCFF8844U;
  } else if (leftPressed_) {
    color = 0xCCFFD166U;
  } else if (interaction_.hover && !escapingWalk && !escapingFly) {
    color = isDesktopVisible ? 0xCC4A8DFFU : 0xCC55EE66U;
  }

  float rx = interaction_.hover ? 74.0F : 66.0F;
  float ry = interaction_.hover ? 58.0F : 66.0F;
  if (leftPressed_) {
    ry = 52.0F;
  }

  const float cx = currentAnchor_.x;
  const float cy = currentAnchor_.y;
  const int newX0 = std::max(0, static_cast<int>(std::floor(cx - rx - 2.0F)));
  const int newY0 = std::max(0, static_cast<int>(std::floor(cy - ry - 2.0F)));
  const int newX1 = std::min(w, static_cast<int>(std::ceil(cx + rx + 2.0F)));
  const int newY1 = std::min(h, static_cast<int>(std::ceil(cy + ry + 2.0F)));

  int oldX0 = newX0;
  int oldY0 = newY0;
  int oldX1 = newX1;
  int oldY1 = newY1;
  bool hadOld = false;
  if (monitorIndex >= 0 && monitorIndex < static_cast<int>(overlayPrevValid_.size()) &&
      overlayPrevValid_[static_cast<std::size_t>(monitorIndex)] != 0U) {
    oldX0 = overlayPrevX0_[static_cast<std::size_t>(monitorIndex)];
    oldY0 = overlayPrevY0_[static_cast<std::size_t>(monitorIndex)];
    oldX1 = overlayPrevX1_[static_cast<std::size_t>(monitorIndex)];
    oldY1 = overlayPrevY1_[static_cast<std::size_t>(monitorIndex)];
    hadOld = true;
    for (int y = std::max(0, oldY0); y < std::min(h, oldY1); ++y) {
      for (int x = std::max(0, oldX0); x < std::min(w, oldX1); ++x) {
        px[y * w + x] = 0x00000000U;
      }
    }
  }

  for (int y = newY0; y < newY1; ++y) {
    for (int x = newX0; x < newX1; ++x) {
      const float dx = (static_cast<float>(x) - cx) / rx;
      const float dy = (static_cast<float>(y) - cy) / ry;
      if ((dx * dx + dy * dy) <= 1.0F) {
        px[y * w + x] = color;
      }
    }
  }

  if (monitorIndex >= 0 && monitorIndex < static_cast<int>(overlayPrevValid_.size())) {
    overlayPrevX0_[static_cast<std::size_t>(monitorIndex)] = newX0;
    overlayPrevY0_[static_cast<std::size_t>(monitorIndex)] = newY0;
    overlayPrevX1_[static_cast<std::size_t>(monitorIndex)] = newX1;
    overlayPrevY1_[static_cast<std::size_t>(monitorIndex)] = newY1;
    overlayPrevValid_[static_cast<std::size_t>(monitorIndex)] = 1U;
  }

  wl_surface_attach(ov.surface, ov.buf.buffer, 0, 0);
  int damageX0 = newX0;
  int damageY0 = newY0;
  int damageX1 = newX1;
  int damageY1 = newY1;
  if (hadOld) {
    damageX0 = std::min(damageX0, oldX0);
    damageY0 = std::min(damageY0, oldY0);
    damageX1 = std::max(damageX1, oldX1);
    damageY1 = std::max(damageY1, oldY1);
  }
  wl_surface_damage_buffer(ov.surface, std::max(0, damageX0), std::max(0, damageY0),
                           std::max(1, damageX1 - damageX0), std::max(1, damageY1 - damageY0));
  if (ov.frameCallback == nullptr) {
    ov.frameCallback = wl_surface_frame(ov.surface);
    if (ov.frameCallback != nullptr) {
      wl_callback_add_listener(ov.frameCallback, &kFrameListener, this);
      ov.frameReady = false;
      ov.lastFrameRequestMs = nowMs();
    }
  }
  wl_surface_commit(ov.surface);
  ov.visible = true;
}

void LayerShellRuntime::hideOverlay(int monitorIndex) {
  if (monitorIndex < 0 || monitorIndex >= static_cast<int>(overlays_.size())) {
    return;
  }
  auto& ov = overlays_[static_cast<std::size_t>(monitorIndex)];
  if (!ov.surface || !ov.visible) {
    return;
  }
  if (ov.frameCallback) {
    wl_callback_destroy(ov.frameCallback);
    ov.frameCallback = nullptr;
  }
  ov.frameReady = true;
  ov.lastFrameRequestMs = 0;
  wl_surface_attach(ov.surface, nullptr, 0, 0);
  wl_surface_commit(ov.surface);
  ov.visible = false;
}

void LayerShellRuntime::dispatch() {
  if (!isReady_ || !display_) {
    return;
  }
  wl_display_dispatch_pending(display_);
  wl_display_flush(display_);

  const int fd = wl_display_get_fd(display_);
  if (fd < 0) {
    return;
  }

  pollfd pfd{};
  pfd.fd = fd;
  pfd.events = POLLIN;
  const int pr = poll(&pfd, 1, 0);  // non-blocking
  if (pr > 0 && (pfd.revents & POLLIN)) {
    if (wl_display_prepare_read(display_) == 0) {
      wl_display_read_events(display_);
    } else {
      wl_display_dispatch_pending(display_);
    }
  }
  wl_display_dispatch_pending(display_);
}

void LayerShellRuntime::syncFromPet(const xm::core::PetSnapshot& pet, int preferredMonitorId, bool isDesktopVisible,
                                    int monitorWidth, int monitorHeight,
                                    const std::vector<xm::core::Rect>& sceneColliders) {
  if (!isReady_) {
    return;
  }
  // Flush pending configure/frame events first, so we don't attach buffers on stale layer state.
  dispatch();
  sceneColliders_ = sceneColliders;

  int monitorIndex = preferredMonitorId;
  if (monitorIndex < 0 || monitorIndex >= static_cast<int>(overlays_.size())) {
    monitorIndex = 0;
  }

  activeOverlayWidth_ = monitorWidth;
  activeOverlayHeight_ = monitorHeight;

  if (activeOverlayMonitor_ >= 0 && activeOverlayMonitor_ != monitorIndex) {
    hideOverlay(activeOverlayMonitor_);
  }
  activeOverlayMonitor_ = monitorIndex;
  redrawBackgrounds();
  redrawOverlay(monitorIndex, pet, isDesktopVisible, monitorWidth, monitorHeight);

  dispatch();
}

LayerShellRuntime::InteractionState LayerShellRuntime::consumeInteraction() {
  InteractionState out = interaction_;
  interaction_.leftClick = false;
  interaction_.rightClick = false;
  interaction_.middleClick = false;
  interaction_.dragUpdated = false;
  interaction_.scenePlace = false;
  interaction_.sceneErase = false;
  return out;
}

bool LayerShellRuntime::ready() const { return isReady_; }

const char* LayerShellRuntime::overlayBackendName() const { return glEnabled_ ? "gles2" : "shm"; }

void LayerShellRuntime::frameDone(void* data, wl_callback* callback, std::uint32_t) {
  auto* self = static_cast<LayerShellRuntime*>(data);
  for (auto& ov : self->overlays_) {
    if (ov.frameCallback == callback) {
      wl_callback_destroy(callback);
      ov.frameCallback = nullptr;
      ov.frameReady = true;
      ov.lastFrameRequestMs = 0;
      return;
    }
  }
  wl_callback_destroy(callback);
}

int LayerShellRuntime::findOverlayMonitorBySurface(wl_surface* surface) const {
  for (std::size_t i = 0; i < overlays_.size(); ++i) {
    if (overlays_[i].surface == surface) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

int LayerShellRuntime::findBackgroundMonitorBySurface(wl_surface* surface) const {
  for (std::size_t i = 0; i < backgrounds_.size(); ++i) {
    if (backgrounds_[i].surface == surface) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

bool LayerShellRuntime::pointerToMonitorPos(float localX, float localY, float& outX, float& outY, int& outMonitor) const {
  if (pointerOverlayMonitor_ >= 0 && pointerOverlayMonitor_ < static_cast<int>(overlayLeft_.size())) {
    outMonitor = pointerOverlayMonitor_;
    outX = static_cast<float>(overlayLeft_[static_cast<std::size_t>(outMonitor)]) + localX;
    outY = static_cast<float>(overlayTop_[static_cast<std::size_t>(outMonitor)]) + localY;
    return true;
  }
  if (pointerBackgroundMonitor_ >= 0) {
    outMonitor = pointerBackgroundMonitor_;
    outX = localX;
    outY = localY;
    return true;
  }
  return false;
}

void LayerShellRuntime::pointerEnter(void* data, wl_pointer*, std::uint32_t, wl_surface* surface, wl_fixed_t sx,
                                     wl_fixed_t sy) {
  auto* self = static_cast<LayerShellRuntime*>(data);
  self->pointerOverlayMonitor_ = self->findOverlayMonitorBySurface(surface);
  self->pointerBackgroundMonitor_ = self->findBackgroundMonitorBySurface(surface);
  self->pointerInsideOverlay_ = self->pointerOverlayMonitor_ >= 0;
  self->pointerInsideBackground_ = self->pointerBackgroundMonitor_ >= 0;
  const float lx = wl_fixed_to_double(sx);
  const float ly = wl_fixed_to_double(sy);
  self->pointerLastLocalX_ = lx;
  self->pointerLastLocalY_ = ly;
  float mx = 0.0F;
  float my = 0.0F;
  int mm = -1;
  if (self->pointerToMonitorPos(lx, ly, mx, my, mm)) {
    self->pointerLastX_ = mx;
    self->pointerLastY_ = my;
    self->pointerLastMonitor_ = mm;
    self->hasPointerLast_ = true;
  }

  self->interaction_.hover = self->pointerInsideOverlay_;
  self->interaction_.leftPressed = self->leftPressed_;
  self->interaction_.rightPressed = self->rightPressed_;
  if (debugInput()) {
    const int m = self->pointerInsideOverlay_ ? self->pointerOverlayMonitor_ : self->pointerBackgroundMonitor_;
    const char* zone = self->pointerInsideOverlay_ ? "overlay" : (self->pointerInsideBackground_ ? "background" : "none");
    std::cerr << "[input] enter zone=" << zone << " monitor=" << m << " x=" << self->pointerLastX_
              << " y=" << self->pointerLastY_ << '\n';
  }
}

void LayerShellRuntime::pointerLeave(void* data, wl_pointer*, std::uint32_t, wl_surface*) {
  auto* self = static_cast<LayerShellRuntime*>(data);
  self->pointerInsideOverlay_ = false;
  if (!self->leftPressed_) {
    self->pointerOverlayMonitor_ = -1;
  }
  self->pointerInsideBackground_ = false;
  self->pointerBackgroundMonitor_ = -1;
  if (!self->leftPressed_ && !self->rightPressed_) {
    self->hasPointerLast_ = false;
  }
  self->interaction_.hover = false;
  self->interaction_.leftPressed = self->leftPressed_;
  self->interaction_.rightPressed = self->rightPressed_;
  if (debugInput()) {
    std::cerr << "[input] leave\n";
  }
}

void LayerShellRuntime::pointerMotion(void* data, wl_pointer*, std::uint32_t, wl_fixed_t sx, wl_fixed_t sy) {
  auto* self = static_cast<LayerShellRuntime*>(data);
  const float lx = wl_fixed_to_double(sx);
  const float ly = wl_fixed_to_double(sy);
  float x = 0.0F;
  float y = 0.0F;
  int monitorId = -1;
  if (!self->pointerToMonitorPos(lx, ly, x, y, monitorId)) {
    return;
  }

  if (self->dragging_) {
    self->currentAnchor_.x = x + self->dragOffsetX_;
    self->currentAnchor_.y = y + self->dragOffsetY_;
    self->currentAnchor_ = self->clampAnchorForMonitor(self->currentAnchor_, self->activeOverlayWidth_,
                                                        self->activeOverlayHeight_);
    self->interaction_.dragUpdated = true;
    self->interaction_.dragMonitorId = monitorId;
    self->interaction_.draggedAnchor = self->currentAnchor_;
  }

  self->pointerLastX_ = x;
  self->pointerLastY_ = y;
  self->pointerLastLocalX_ = lx;
  self->pointerLastLocalY_ = ly;
  self->pointerLastMonitor_ = monitorId;
  self->hasPointerLast_ = true;
  self->interaction_.hover = self->pointerInsideOverlay_;
  if (debugInput() && self->pointerInsideOverlay_) {
    std::cerr << "[input] motion x=" << x << " y=" << y << " left=" << self->leftPressed_ << '\n';
  }
}

void LayerShellRuntime::pointerButton(void* data, wl_pointer*, std::uint32_t, std::uint32_t, std::uint32_t button,
                                      std::uint32_t state) {
  auto* self = static_cast<LayerShellRuntime*>(data);
  if (!self->pointerInsideOverlay_ && !self->pointerInsideBackground_ && !self->leftPressed_ &&
      !self->rightPressed_ && !self->middlePressed_) {
    return;
  }

  const bool pressed = state == WL_POINTER_BUTTON_STATE_PRESSED;

  const bool isLeft = (button == BTN_LEFT) || (button == 272);
  const bool isRight = (button == BTN_RIGHT) || (button == 273);
  const bool isMiddle = (button == BTN_MIDDLE) || (button == 274);

  if (isLeft) {
    if (pressed) {
      if (self->pointerInsideOverlay_) {
        self->leftPressed_ = true;
        if (self->hasPointerLast_) {
          self->dragging_ = true;
          self->dragOffsetX_ = self->currentAnchor_.x - self->pointerLastX_;
          self->dragOffsetY_ = self->currentAnchor_.y - self->pointerLastY_;
        }
      }
    } else {
      if (self->leftPressed_ && self->pointerInsideOverlay_) {
        self->interaction_.leftClick = true;
      }
      if (self->pointerInsideBackground_) {
        self->interaction_.scenePlace = true;
        self->interaction_.sceneMonitorId = self->pointerBackgroundMonitor_;
        self->interaction_.scenePoint = xm::core::Vec2{self->pointerLastX_, self->pointerLastY_};
      }
      self->leftPressed_ = false;
      self->dragging_ = false;
    }
  } else if (isRight) {
    if (pressed) {
      if (self->pointerInsideOverlay_) {
        self->rightPressed_ = true;
      }
    } else {
      if (self->rightPressed_ && self->pointerInsideOverlay_) {
        self->interaction_.rightClick = true;
        self->altStyle_ = !self->altStyle_;
      }
      if (self->pointerInsideBackground_) {
        self->interaction_.sceneErase = true;
        self->interaction_.sceneMonitorId = self->pointerBackgroundMonitor_;
        self->interaction_.scenePoint = xm::core::Vec2{self->pointerLastX_, self->pointerLastY_};
      }
      self->rightPressed_ = false;
    }
  } else if (isMiddle) {
    if (pressed) {
      if (self->pointerInsideOverlay_ || self->pointerInsideBackground_) {
        self->middlePressed_ = true;
      }
    } else {
      if (self->middlePressed_) {
        self->interaction_.middleClick = true;
      }
      self->middlePressed_ = false;
    }
  }

  self->interaction_.leftPressed = self->leftPressed_;
  self->interaction_.rightPressed = self->rightPressed_;
  self->interaction_.middlePressed = self->middlePressed_;
  if (debugInput()) {
    std::cerr << "[input] button code=" << button << " pressed=" << pressed << " left=" << self->leftPressed_
              << " right=" << self->rightPressed_ << " middle=" << self->middlePressed_ << '\n';
  }
}

void LayerShellRuntime::pointerAxis(void*, wl_pointer*, std::uint32_t, std::uint32_t, wl_fixed_t) {}
void LayerShellRuntime::pointerFrame(void*, wl_pointer*) {}
void LayerShellRuntime::pointerAxisSource(void*, wl_pointer*, std::uint32_t) {}
void LayerShellRuntime::pointerAxisStop(void*, wl_pointer*, std::uint32_t, std::uint32_t) {}
void LayerShellRuntime::pointerAxisDiscrete(void*, wl_pointer*, std::uint32_t, std::int32_t) {}

void LayerShellRuntime::seatCapabilities(void* data, wl_seat* seat, std::uint32_t capabilities) {
  auto* self = static_cast<LayerShellRuntime*>(data);
  const bool hasPointer = (capabilities & WL_SEAT_CAPABILITY_POINTER) != 0;

  if (hasPointer && self->pointer_ == nullptr) {
    self->pointer_ = wl_seat_get_pointer(seat);
    if (self->pointer_ != nullptr && !self->pointerListenerInstalled_) {
      static const wl_pointer_listener kPointerListener = {
          .enter = &LayerShellRuntime::pointerEnter,
          .leave = &LayerShellRuntime::pointerLeave,
          .motion = &LayerShellRuntime::pointerMotion,
          .button = &LayerShellRuntime::pointerButton,
          .axis = &LayerShellRuntime::pointerAxis,
          .frame = &LayerShellRuntime::pointerFrame,
          .axis_source = &LayerShellRuntime::pointerAxisSource,
          .axis_stop = &LayerShellRuntime::pointerAxisStop,
          .axis_discrete = &LayerShellRuntime::pointerAxisDiscrete,
      };
      wl_pointer_add_listener(self->pointer_, &kPointerListener, self);
      self->pointerListenerInstalled_ = true;
      if (debugInput()) {
        std::cerr << "[input] pointer listener installed\n";
      }
    }
  } else if (!hasPointer && self->pointer_ != nullptr) {
    wl_pointer_destroy(self->pointer_);
    self->pointer_ = nullptr;
    self->pointerListenerInstalled_ = false;
  }
}

void LayerShellRuntime::seatName(void*, wl_seat*, const char*) {}

}  // namespace xm::platform::wayland
