#pragma once

#include <cstdint>
#include <vector>

#include <wayland-util.h>

#include "xm/core/pet_core.h"

struct wl_buffer;
struct wl_callback;
struct wl_compositor;
struct wl_display;
struct wl_output;
struct wl_pointer;
struct wl_registry;
struct wl_seat;
struct wl_shm;
struct wl_surface;
struct zwlr_layer_shell_v1;
struct zwlr_layer_surface_v1;

namespace xm::platform::wayland {

class LayerShellRuntime {
 public:
  LayerShellRuntime();
  ~LayerShellRuntime();

  LayerShellRuntime(const LayerShellRuntime&) = delete;
  LayerShellRuntime& operator=(const LayerShellRuntime&) = delete;

  bool initialize();
  void shutdown();
  void dispatch();
  void syncFromPet(const xm::core::PetSnapshot& pet, int preferredMonitorId, bool isDesktopVisible,
                  int monitorWidth, int monitorHeight, const std::vector<xm::core::Rect>& sceneColliders);
  struct InteractionState {
    bool hover{false};
    bool leftPressed{false};
    bool rightPressed{false};
    bool middlePressed{false};
    bool leftClick{false};
    bool rightClick{false};
    bool middleClick{false};
    bool dragUpdated{false};
    int dragMonitorId{-1};
    xm::core::Vec2 draggedAnchor{};
    bool scenePlace{false};
    bool sceneErase{false};
    int sceneMonitorId{-1};
    xm::core::Vec2 scenePoint{};
  };
  InteractionState consumeInteraction();

  [[nodiscard]] bool ready() const;
  [[nodiscard]] const char* overlayBackendName() const;
  static void frameDone(void* data, wl_callback* callback, std::uint32_t time);

  struct Buffer {
    void* data{nullptr};
    wl_buffer* buffer{nullptr};
    int width{0};
    int height{0};
    int stride{0};
    int size{0};
  };

  struct Layer {
    wl_output* output{nullptr};
    wl_surface* surface{nullptr};
    zwlr_layer_surface_v1* layerSurface{nullptr};
    void* eglWindow{nullptr};
    void* eglSurface{nullptr};
    Buffer buf;
    std::uint32_t width{0};
    std::uint32_t height{0};
    bool configured{false};
    bool visible{false};
    wl_callback* frameCallback{nullptr};
    bool frameReady{true};
    std::int64_t lastFrameRequestMs{0};
  };

 private:
  bool initGlobals();
  bool initInput();
  bool createLayers();
  bool createLayer(Layer& layer, wl_output* output, bool overlay);
  void destroyLayer(Layer& layer);
  bool initGl();
  void shutdownGl();
  bool ensureGlLayerSurface(Layer& layer);
  bool redrawOverlayGl(Layer& layer, bool isDesktopVisible);

  void redrawBackgrounds();
  void redrawOverlay(int monitorIndex, const xm::core::PetSnapshot& pet, bool isDesktopVisible, int monitorWidth,
                     int monitorHeight);
  void hideOverlay(int monitorIndex);

  void ensureBuffer(Layer& layer);
  void fillBuffer(Layer& layer, std::uint32_t argb);
  xm::core::Vec2 clampAnchorForMonitor(const xm::core::Vec2& anchor, int monitorWidth, int monitorHeight) const;
  int findOverlayMonitorBySurface(wl_surface* surface) const;
  int findBackgroundMonitorBySurface(wl_surface* surface) const;
  bool pointerToMonitorPos(float localX, float localY, float& outX, float& outY, int& outMonitor) const;

  static void pointerEnter(void* data, wl_pointer* pointer, std::uint32_t serial, wl_surface* surface, wl_fixed_t sx,
                           wl_fixed_t sy);
  static void pointerLeave(void* data, wl_pointer* pointer, std::uint32_t serial, wl_surface* surface);
  static void pointerMotion(void* data, wl_pointer* pointer, std::uint32_t time, wl_fixed_t sx, wl_fixed_t sy);
  static void pointerButton(void* data, wl_pointer* pointer, std::uint32_t serial, std::uint32_t time,
                            std::uint32_t button, std::uint32_t state);
  static void pointerAxis(void* data, wl_pointer* pointer, std::uint32_t time, std::uint32_t axis, wl_fixed_t value);
  static void pointerFrame(void* data, wl_pointer* pointer);
  static void pointerAxisSource(void* data, wl_pointer* pointer, std::uint32_t axis_source);
  static void pointerAxisStop(void* data, wl_pointer* pointer, std::uint32_t time, std::uint32_t axis);
  static void pointerAxisDiscrete(void* data, wl_pointer* pointer, std::uint32_t axis, std::int32_t discrete);
  static void seatCapabilities(void* data, wl_seat* seat, std::uint32_t capabilities);
  static void seatName(void* data, wl_seat* seat, const char* name);

  wl_display* display_{nullptr};
  wl_registry* registry_{nullptr};
  wl_compositor* compositor_{nullptr};
  wl_seat* seat_{nullptr};
  wl_pointer* pointer_{nullptr};
  wl_shm* shm_{nullptr};
  zwlr_layer_shell_v1* layerShell_{nullptr};
  bool glEnabled_{false};
  void* eglDisplay_{nullptr};
  void* eglContext_{nullptr};
  void* eglConfig_{nullptr};
  unsigned glProgram_{0};
  int glAttrPos_{-1};
  int glUniColor_{-1};
  int glUniCenter_{-1};
  int glUniRadius_{-1};
  int glUniResolution_{-1};

  std::vector<wl_output*> outputs_;
  std::vector<Layer> backgrounds_;
  std::vector<Layer> overlays_;

  bool isReady_{false};
  int activeOverlayMonitor_{-1};
  int activeOverlayWidth_{0};
  int activeOverlayHeight_{0};
  xm::core::Vec2 currentAnchor_{260.0F, 260.0F};

  bool pointerInsideOverlay_{false};
  int pointerOverlayMonitor_{-1};
  int pointerBackgroundMonitor_{-1};
  bool pointerInsideBackground_{false};
  float pointerLastX_{0.0F};
  float pointerLastY_{0.0F};
  float pointerLastLocalX_{0.0F};
  float pointerLastLocalY_{0.0F};
  int pointerLastMonitor_{-1};
  bool hasPointerLast_{false};
  bool leftPressed_{false};
  bool rightPressed_{false};
  bool middlePressed_{false};
  bool dragging_{false};
  float dragOffsetX_{0.0F};
  float dragOffsetY_{0.0F};
  bool altStyle_{false};
  bool pointerListenerInstalled_{false};
  std::uint32_t lastBgColor_{0xFFFFFFFFU};
  std::uint64_t lastBgSceneSig_{0};
  bool bgPainted_{false};
  std::vector<xm::core::Rect> sceneColliders_;
  std::vector<int> overlayLeft_;
  std::vector<int> overlayTop_;
  std::vector<int> overlayPrevX0_;
  std::vector<int> overlayPrevY0_;
  std::vector<int> overlayPrevX1_;
  std::vector<int> overlayPrevY1_;
  std::vector<std::uint8_t> overlayPrevValid_;
  std::vector<std::uint8_t> overlayBufferCleared_;

  InteractionState interaction_;
};

}  // namespace xm::platform::wayland
