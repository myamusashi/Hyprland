#include <Compositor.hpp>
#include <animation/AnimationManager.hpp>
#include <config/ConfigValue.hpp>
#include <config/lua/ConfigManager.hpp>
#include <config/shared/animation/AnimationTree.hpp>
#include <config/shared/inotify/ConfigWatcher.hpp>
#include <config/supplementary/jeremy/Jeremy.hpp>
#include <desktop/view/WLSurface.hpp>
#include <event/EventBus.hpp>
#include <layout/LayoutManager.hpp>
#include <managers/SeatManager.hpp>
#include <managers/SessionLockManager.hpp>
#include <managers/eventLoop/EventLoopManager.hpp>
#include <output/Monitor.hpp>
#include <protocols/FractionalScale.hpp>
#include <protocols/LayerShell.hpp>
#include <protocols/LockNotify.hpp>
#include <protocols/PresentationTime.hpp>
#include <protocols/SessionLock.hpp>
#include <protocols/core/Compositor.hpp>
#include <protocols/core/Output.hpp>
#include <protocols/core/Seat.hpp>
#include <protocols/core/Subcompositor.hpp>
#include <render/ElementRenderer.hpp>
#include <render/Renderer.hpp>
#include <render/SyncFDManager.hpp>
#include <state/MonitorState.hpp>

#include <array>
#include <gtest/gtest.h>
#include <initializer_list>
#include <memory>
#include <sys/socket.h>

using namespace Hyprutils::OS;

class CLayerSurfaceTestOutput : public Aquamarine::IOutput {
public:
  bool commit() override {
    ADD_FAILURE() << "Unexpected output commit";
    return false;
  }
  bool test() override {
    ADD_FAILURE() << "Unexpected output test";
    return false;
  }
  SP<Aquamarine::IBackendImplementation> getBackend() override {
    return nullptr;
  }
  std::vector<SDRMFormat> getRenderFormats() override { return {}; }
  bool pendingPageFlip() override { return false; }
  bool pendingIdleFrame() override { return false; }
};

class CLayerSurfaceTestRenderer : public Render::IHyprRenderer {
public:
  CLayerSurfaceTestRenderer() { m_cursorHidden = true; }

  eType type() override { return RT_GL; }
  Render::SRenderResult endRender(const std::function<void()> &) override {
    ADD_FAILURE() << "Unexpected rendering";
    return {};
  }
  void submitImplicitSync() override { ; }
  UP<Render::ISyncFDManager> createSyncFDManager() override { return nullptr; }
  WP<Render::IElementRenderer> elementRenderer() override { return nullptr; }
  SP<Render::ITexture> createStencilTexture(int, int) override {
    return nullptr;
  }
  using Render::IHyprRenderer::createTexture;
  SP<Render::ITexture> createTexture(bool) override { return nullptr; }
  SP<Render::ITexture> createTexture(uint32_t, uint8_t *, uint32_t,
                                     const Vector2D &, bool, bool) override {
    return nullptr;
  }
  SP<Render::ITexture>
  createTexture(const Aquamarine::SDMABUFAttrs &, bool,
                const NColorManagement::SColorRepresentation &) override {
    return nullptr;
  }
  SP<Render::ITexture> createTexture(int, int, unsigned char *) override {
    return nullptr;
  }
  SP<Render::ITexture> createTexture(cairo_surface_t *) override {
    return nullptr;
  }
  SP<Render::ITexture> createTexture(std::span<const float>, size_t) override {
    return nullptr;
  }
  bool explicitSyncSupported() override { return false; }
  bool fp16Supported() override { return false; }
  std::vector<SDRMFormat> getDRMFormats() override { return {}; }
  std::vector<uint64_t> getDRMFormatModifiers(DRMFormat) override { return {}; }
  SP<Render::IFramebuffer> createFB(const std::string &) override {
    ADD_FAILURE() << "Unexpected framebuffer allocation";
    return nullptr;
  }
  void disableScissor() override { ; }
  void blend(bool) override { ; }
  void drawShadow(Render::CRenderContext &, const CBox &, Math::SCornerRadii,
                  float, int, const Config::CGradientValueData &, float,
                  const Render::SWindowRenderPresentation &) override {
    ADD_FAILURE() << "Unexpected shadow draw";
  }
  void drawShadow(Render::CRenderContext &, const CBox &, Math::SCornerRadii,
                  float, int, const Config::CGradientValueData &,
                  const Config::CGradientValueData &, float, float,
                  const Render::SWindowRenderPresentation &) override {
    ADD_FAILURE() << "Unexpected shadow draw";
  }
  void drawGlow(Render::CRenderContext &, const CBox &, Math::SCornerRadii,
                float, int, const Config::CGradientValueData &,
                float) override {
    ADD_FAILURE() << "Unexpected glow draw";
  }
  void drawGlow(Render::CRenderContext &, const CBox &, Math::SCornerRadii,
                float, int, const Config::CGradientValueData &,
                const Config::CGradientValueData &, float, float) override {
    ADD_FAILURE() << "Unexpected glow draw";
  }
  void setViewport(int, int, int, int) override { ; }
  SP<Render::IFramebuffer>
  blurFramebuffer(Render::CRenderContext &, SP<Render::IFramebuffer>, float,
                  const CRegion &, const Render::SBlurContext &) override {
    ADD_FAILURE() << "Unexpected blur";
    return nullptr;
  }
  void refreshBlurProvider() override { ; }
  void expandBlurDamage(CRegion &, float) const override { ; }
  bool blurProviderIsAnimated(Render::CRenderContext &) const override {
    return false;
  }
  bool blurProviderRequiresLiveBlur() const override { return false; }
  bool reloadShaders(const std::string &) override { return false; }

private:
  void renderOffToMain(Render::CRenderContext &,
                       SP<Render::IFramebuffer>) override {
    ADD_FAILURE() << "Unexpected rendering";
  }
  SP<Render::IRenderbuffer>
  getOrCreateRenderbufferInternal(SP<Aquamarine::IBuffer>, uint32_t) override {
    ADD_FAILURE() << "Unexpected renderbuffer allocation";
    return nullptr;
  }
};

class CLayerSurfaceTestTexture : public Render::ITexture {
public:
  void setTexParameter(GLenum, GLint) override { ADD_FAILURE(); }
  void allocate(const Vector2D &, uint32_t) override { ADD_FAILURE(); }
  void update(uint32_t, uint8_t *, uint32_t, const CRegion &) override {
    ADD_FAILURE();
  }
};

class CLayerSurfaceTestBuffer : public IHLBuffer {
public:
  Aquamarine::eBufferCapability caps() override {
    return Aquamarine::BUFFER_CAPABILITY_NONE;
  }
  Aquamarine::eBufferType type() override {
    return Aquamarine::BUFFER_TYPE_MISC;
  }
  void update(const CRegion &) override { ADD_FAILURE(); }
  bool isSynchronous() override { return false; }
  bool good() override { return true; }
};

class CLayerSurfacePartialDamageTest : public ::testing::Test {
protected:
  void SetUp() override {
    m_display.reset(wl_display_create());
    ASSERT_TRUE(m_display);
    std::array<int, 2> sockets = {
        -1,
        -1,
    };
    ASSERT_EQ(
        socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets.data()), 0);
    CFileDescriptor server{sockets[0]};
    m_socket = CFileDescriptor{sockets[1]};
    m_client = wl_client_create(m_display.get(), server.get());
    ASSERT_NE(m_client, nullptr);
    server.take();

    m_previousCompositor = std::move(g_pCompositor);
    m_previousEventLoop = std::move(g_pEventLoopManager);
    m_previousRenderer = std::move(g_pHyprRenderer);
    m_previousSeatManager = std::move(g_pSeatManager);
    m_previousSessionLockMgr = std::move(g_pSessionLockManager);
    m_previousLayoutManager = std::move(g_layoutManager);
    m_previousMonitorState = std::move(State::monitorState());
    m_previousEventBus = std::move(Event::bus());
    m_previousConfig = std::move(Config::mgr());
    m_previousWatcher = std::move(Config::watcher());
    m_previousAnimations = std::move(Animation::mgr());
    m_previousTree = std::move(Config::animationTree());
    m_previousPresentation = std::move(PROTO::presentation);
    m_previousCoreCompositor = std::move(PROTO::compositor);
    m_previousSubcompositor = std::move(PROTO::subcompositor);
    m_previousFractional = std::move(PROTO::fractional);
    m_previousSeat = std::move(PROTO::seat);
    m_previousLockNotify = std::move(PROTO::lockNotify);
    m_previousSessionLock = std::move(PROTO::sessionLock);
    m_previousOutputs = std::move(PROTO::outputs);
    m_installedGlobals = true;

    Event::bus() = makeUnique<Event::CEventBus>();
    State::monitorState() = makeUnique<State::CMonitorStateTracker>();
    g_pCompositor = makeUnique<CCompositor>(true);
    g_pCompositor->m_wlDisplay = m_display.get();
    g_pCompositor->m_wlEventLoop = wl_display_get_event_loop(m_display.get());
    g_pCompositor->m_explicitConfigPath = "layer-surface-test.lua";
    Aquamarine::SBackendImplementationOptions backend;
    backend.backendType = Aquamarine::AQ_BACKEND_NULL;
    g_pCompositor->m_aqBackend =
        Aquamarine::CBackend::create({backend}, Aquamarine::SBackendOptions{});
    ASSERT_TRUE(g_pCompositor->m_aqBackend);
    g_pCompositor->m_sessionActive = false;
    Config::Supplementary::Jeremy::flushCachedCfgPath();
    Config::watcher() = makeUnique<Config::CConfigWatcher>();
    Config::mgr() = makeUnique<Config::Lua::CConfigManager>();
    CConfigValueBase::flushCaches();
    Animation::mgr() = makeUnique<Animation::CHyprAnimationManager>();
    Config::animationTree() = makeUnique<Config::CAnimationTreeController>();
    g_layoutManager = makeUnique<Layout::CLayoutManager>();
    g_pEventLoopManager = makeUnique<CEventLoopManager>(
        m_display.get(), g_pCompositor->m_wlEventLoop);
    g_pHyprRenderer = makeUnique<CLayerSurfaceTestRenderer>();
    wl_event_source_timer_update(g_pHyprRenderer->m_cursorTicker, 0);

    PROTO::presentation = makeUnique<CPresentationProtocol>(
        &wp_presentation_interface, 2, "layer-surface-test");
    PROTO::compositor = makeUnique<CWLCompositorProtocol>(
        &wl_compositor_interface, 6, "layer-surface-test-compositor");
    PROTO::subcompositor = makeUnique<CWLSubcompositorProtocol>(
        &wl_subcompositor_interface, 1, "layer-surface-test-subcompositor");
    PROTO::fractional = makeUnique<CFractionalScaleProtocol>(
        &wp_fractional_scale_manager_v1_interface, 1,
        "layer-surface-test-fractional");
    PROTO::seat = makeUnique<CWLSeatProtocol>(&wl_seat_interface, 9,
                                              "layer-surface-test-seat");
    PROTO::lockNotify =
        makeUnique<CLockNotifyProtocol>(&hyprland_lock_notifier_v1_interface, 1,
                                        "layer-surface-test-lock-notify");
    PROTO::sessionLock =
        makeUnique<CSessionLockProtocol>(&ext_session_lock_manager_v1_interface,
                                         1, "layer-surface-test-session-lock");
    g_pSeatManager = makeUnique<CSeatManager>();
    g_pSessionLockManager = makeUnique<CSessionLockManager>();

    m_monitor =
        makeShared<Monitor::CMonitor>(makeShared<CLayerSurfaceTestOutput>());
    m_monitor->m_self = m_monitor;
    m_monitor->m_id = 1;
    m_monitor->m_name = "TEST-1";
    m_monitor->m_enabled = true;
    m_monitor->m_dpmsStatus = true;
    m_monitor->m_position = {0, 0};
    m_monitor->m_size = {1920, 1080};
    m_monitor->m_pixelSize = {1920, 1080};
    m_monitor->m_transformedSize = {1920, 1080};
    m_monitor->m_scale = 1.F;
    m_monitor->m_damage.setSize(m_monitor->m_transformedSize);
    m_monitor->m_damage.rotate();
    Event::bus()->m_events.monitor.added.emit(m_monitor);
    PROTO::outputs[m_monitor->m_name] = makeShared<CWLOutputProtocol>(
        &wl_output_interface, 4, "layer-surface-test-output", m_monitor);

    m_compositorId = m_nextID++;
    m_subcompositorId = m_nextID++;
    m_sessionLockId = m_nextID++;
    m_outputId = m_nextID++;
    PROTO::compositor->bindManager(m_client, nullptr, 6, m_compositorId);
    PROTO::subcompositor->bindManager(m_client, nullptr, 1, m_subcompositorId);
    PROTO::sessionLock->bindManager(m_client, nullptr, 1, m_sessionLockId);
    PROTO::outputs[m_monitor->m_name]->bindManager(m_client, nullptr, 4,
                                                   m_outputId);
  }

  void TearDown() override {
    if (m_display)
      wl_display_destroy_clients(m_display.get());
    m_monitor.reset();
    if (!m_installedGlobals)
      return;

    PROTO::outputs = std::move(m_previousOutputs);
    g_pSessionLockManager = std::move(m_previousSessionLockMgr);
    PROTO::sessionLock = std::move(m_previousSessionLock);
    PROTO::lockNotify = std::move(m_previousLockNotify);
    g_pSeatManager = std::move(m_previousSeatManager);
    PROTO::seat = std::move(m_previousSeat);
    PROTO::subcompositor = std::move(m_previousSubcompositor);
    PROTO::compositor = std::move(m_previousCoreCompositor);
    PROTO::fractional = std::move(m_previousFractional);
    PROTO::presentation = std::move(m_previousPresentation);
    g_pHyprRenderer = std::move(m_previousRenderer);
    g_pEventLoopManager = std::move(m_previousEventLoop);
    g_layoutManager = std::move(m_previousLayoutManager);
    Animation::mgr() = std::move(m_previousAnimations);
    Config::animationTree() = std::move(m_previousTree);
    Config::mgr() = std::move(m_previousConfig);
    Config::watcher() = std::move(m_previousWatcher);
    if (Config::mgr())
      CConfigValueBase::flushCaches();
    g_pCompositor = std::move(m_previousCompositor);
    State::monitorState() = std::move(m_previousMonitorState);
    Event::bus() = std::move(m_previousEventBus);
    Config::Supplementary::Jeremy::flushCachedCfgPath();
  }

  void request(uint32_t id, uint32_t opcode,
               std::initializer_list<uint32_t> args = {}) {
    std::vector<uint32_t> message = {
        id,
        sc<uint32_t>((args.size() + 2) * sizeof(uint32_t) << 16) | opcode,
    };
    message.insert(message.end(), args);
    const auto size = message.size() * sizeof(uint32_t);
    ASSERT_EQ(send(m_socket.get(), message.data(), size, MSG_NOSIGNAL),
              sc<ssize_t>(size));
    ASSERT_EQ(
        wl_event_loop_dispatch(wl_display_get_event_loop(m_display.get()), 0),
        0);
  }

  SP<IHLBuffer> createBuffer(const Vector2D &size) {
    auto buffer = makeShared<CLayerSurfaceTestBuffer>();
    auto bufWire = makeShared<CWlBuffer>(m_client, 1, m_nextID++);
    buffer->m_resource = CWLBufferResource::create(bufWire);
    buffer->m_resource->m_buffer = buffer;
    buffer->size = size;
    buffer->m_texture = makeShared<CLayerSurfaceTestTexture>();
    m_buffers.emplace_back(buffer);
    return buffer;
  }

  struct SCreatedLock {
    uint32_t lockId = 0;
    uint32_t surfId = 0;
    uint32_t lockSurfId = 0;
    SP<IHLBuffer> buffer;
  };

  SCreatedLock createSessionLock() {
    const uint32_t lockId = m_nextID++;
    const uint32_t surfId = m_nextID++;
    const uint32_t lockSurfId = m_nextID++;

    request(m_sessionLockId, 1, {lockId}); // ext_session_lock_manager_v1.lock
    request(m_compositorId, 0, {surfId});  // wl_compositor.create_surface
    request(lockId, 1,
            {lockSurfId, surfId,
             m_outputId});       // ext_session_lock_v1.get_lock_surface
    request(lockSurfId, 1, {1}); // ext_session_lock_surface_v1.ack_configure

    auto buffer = createBuffer(m_monitor->m_size);
    request(surfId, 1,
            {wl_resource_get_id(buffer->m_resource->getResource()), 0,
             0}); // wl_surface.attach
    commit(surfId);

    return SCreatedLock{
        .lockId = lockId,
        .surfId = surfId,
        .lockSurfId = lockSurfId,
        .buffer = buffer,
    };
  }

  void commit(uint32_t surfId) {
    request(surfId, 6); // wl_surface.commit
  }

  CRegion takeDamage() {
    CRegion damage = m_monitor->m_damage.getBufferDamage(1);
    m_monitor->m_damage.rotate();
    return damage;
  }

  void expectDamage(CRegion expected) {
    CRegion actual = takeDamage();
    const auto actExt = actual.getExtents();
    const auto expExt = expected.getExtents();
    EXPECT_TRUE(pixman_region32_equal(actual.pixman(), expected.pixman()))
        << "actual=(" << actExt.x << "," << actExt.y << "," << actExt.w << ","
        << actExt.h << ") empty=" << actual.empty() << " expected=(" << expExt.x
        << "," << expExt.y << "," << expExt.w << "," << expExt.h << ")";
  }

  wl_client *m_client = nullptr;
  uint32_t m_nextID = 2;
  uint32_t m_compositorId = 0;
  uint32_t m_subcompositorId = 0;
  uint32_t m_sessionLockId = 0;
  uint32_t m_outputId = 0;
  PHLMONITOR m_monitor;
  std::vector<SP<IHLBuffer>> m_buffers;

private:
  std::unique_ptr<wl_display, decltype(&wl_display_destroy)> m_display{
      nullptr, wl_display_destroy};
  CFileDescriptor m_socket;
  bool m_installedGlobals = false;
  UP<CCompositor> m_previousCompositor;
  UP<CEventLoopManager> m_previousEventLoop;
  UP<Render::IHyprRenderer> m_previousRenderer;
  UP<CSeatManager> m_previousSeatManager;
  UP<CSessionLockManager> m_previousSessionLockMgr;
  UP<Layout::CLayoutManager> m_previousLayoutManager;
  UP<State::CMonitorStateTracker> m_previousMonitorState;
  UP<Event::CEventBus> m_previousEventBus;
  UP<Config::IConfigManager> m_previousConfig;
  UP<Config::CConfigWatcher> m_previousWatcher;
  UP<Animation::CHyprAnimationManager> m_previousAnimations;
  UP<Config::CAnimationTreeController> m_previousTree;
  UP<CPresentationProtocol> m_previousPresentation;
  UP<CWLCompositorProtocol> m_previousCoreCompositor;
  UP<CWLSubcompositorProtocol> m_previousSubcompositor;
  UP<CFractionalScaleProtocol> m_previousFractional;
  UP<CWLSeatProtocol> m_previousSeat;
  UP<CLockNotifyProtocol> m_previousLockNotify;
  UP<CSessionLockProtocol> m_previousSessionLock;
  std::unordered_map<std::string, SP<CWLOutputProtocol>> m_previousOutputs;
};

TEST_F(CLayerSurfacePartialDamageTest,
       SessionLockSurfacePreservesPartialDamageAndSubsurfaceDamage) {
  *CConfigValue<Config::BOOL>("misc:session_lock_xray").ptr() = false;

  auto lock = createSessionLock();
  // Initial map damages the full monitor.
  EXPECT_TRUE(pixman_region32_equal(takeDamage().pixman(),
                                    CRegion{0, 0, 1920, 1080}.pixman()));

  g_pSessionLockManager->onLockscreenRenderedOnMonitor(m_monitor->m_id);
  ASSERT_TRUE(g_pSessionLockManager->clientLocked());

  // Subsequent commit on ext_session_lock_surface_v1 must preserve partial
  // damage.
  request(lock.surfId, 1,
          {wl_resource_get_id(lock.buffer->m_resource->getResource()), 0,
           0});                              // wl_surface.attach
  request(lock.surfId, 2, {10, 20, 30, 15}); // wl_surface.damage
  commit(lock.surfId);
  expectDamage(CRegion{10, 20, 30, 15});

  // A subsurface attached to the lock surface must also produce partial damage
  // at its position.
  const uint32_t subSurfId = m_nextID++;
  const uint32_t subRoleId = m_nextID++;
  request(m_compositorId, 0, {subSurfId}); // wl_compositor.create_surface
  request(
      m_subcompositorId, 1,
      {subRoleId, subSurfId, lock.surfId}); // wl_subcompositor.get_subsurface
  request(subRoleId, 1, {100, 120});        // wl_subsurface.set_position
  request(subRoleId, 5);                    // wl_subsurface.set_desync
  auto subBuf = createBuffer({80, 40});
  request(subSurfId, 1,
          {wl_resource_get_id(subBuf->m_resource->getResource()), 0, 0});
  commit(subSurfId);
  takeDamage();

  request(subSurfId, 1,
          {wl_resource_get_id(subBuf->m_resource->getResource()), 0, 0});
  request(subSurfId, 2, {5, 6, 20, 10});
  commit(subSurfId);
  expectDamage(CRegion{105, 126, 20, 10});

  // With session_lock_xray enabled, lock surface commits must still preserve
  // partial damage.
  *CConfigValue<Config::BOOL>("misc:session_lock_xray").ptr() = true;
  request(lock.surfId, 1,
          {wl_resource_get_id(lock.buffer->m_resource->getResource()), 0, 0});
  request(lock.surfId, 2, {12, 24, 36, 18});
  commit(lock.surfId);
  EXPECT_TRUE(pixman_region32_equal(takeDamage().pixman(),
                                    CRegion{12, 24, 36, 18}.pixman()));

  // Unlocking must damage the full monitor.
  request(lock.lockId, 2); // ext_session_lock_v1.unlock_and_destroy
  EXPECT_TRUE(pixman_region32_equal(takeDamage().pixman(),
                                    CRegion{0, 0, 1920, 1080}.pixman()));
}
