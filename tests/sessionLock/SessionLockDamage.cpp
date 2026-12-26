#include <Compositor.hpp>
#include <animation/AnimationManager.hpp>
#include <config/ConfigValue.hpp>
#include <config/lua/ConfigManager.hpp>
#include <config/shared/animation/AnimationTree.hpp>
#include <config/shared/inotify/ConfigWatcher.hpp>
#include <config/supplementary/jeremy/Jeremy.hpp>
#include <event/EventBus.hpp>
#include <eventLoop/EventLoopManager.hpp>
#include <layout/LayoutManager.hpp>
#include <output/Monitor.hpp>
#include <pointer/PointerManager.hpp>
#include <pointer/cursor/CursorVisibilityController.hpp>
#include <protocols/FractionalScale.hpp>
#include <protocols/InputCapture.hpp>
#include <protocols/LockNotify.hpp>
#include <protocols/PresentationTime.hpp>
#include <protocols/SessionLock.hpp>
#include <protocols/core/Compositor.hpp>
#include <protocols/core/Output.hpp>
#include <protocols/core/Seat.hpp>
#include <protocols/core/Subcompositor.hpp>
#include <render/Texture.hpp>
#include <seat/SeatManager.hpp>
#include <sessionLock/SessionLockManager.hpp>
#include <state/MonitorState.hpp>

#include <array>
#include <gtest/gtest.h>
#include <initializer_list>
#include <memory>
#include <sys/socket.h>
#include <unordered_map>

using namespace Hyprutils::OS;

class CSessionLockDamageTestOutput : public Aquamarine::IOutput {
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
        if (!Core::compositor() || !Core::compositor()->m_aqBackend || Core::compositor()->m_aqBackend->getImplementations().empty())
            return nullptr;
        return Core::compositor()->m_aqBackend->getImplementations().front();
    }
    std::vector<SDRMFormat> getRenderFormats() override {
        return {};
    }
    bool pendingPageFlip() override {
        return false;
    }
    bool pendingIdleFrame() override {
        return false;
    }
};

class CSessionLockDamageTestTexture : public Render::ITexture {
  public:
    void setTexParameter(GLenum, GLint) override {
        ADD_FAILURE();
    }
    void allocate(const Vector2D&, uint32_t) override {
        ADD_FAILURE();
    }
    void update(uint32_t, uint8_t*, uint32_t, const CRegion&) override {
        ADD_FAILURE();
    }
};

class CSessionLockDamageTestBuffer : public IHLBuffer {
  public:
    Aquamarine::eBufferCapability caps() override {
        return Aquamarine::BUFFER_CAPABILITY_NONE;
    }
    Aquamarine::eBufferType type() override {
        return Aquamarine::BUFFER_TYPE_MISC;
    }
    void update(const CRegion&) override {
        ADD_FAILURE();
    }
    bool isSynchronous() override {
        return false;
    }
    bool good() override {
        return true;
    }
};

class CSessionLockDamageTest : public ::testing::Test {
  protected:
    void SetUp() override {
        m_display.reset(wl_display_create());
        ASSERT_TRUE(m_display);
        std::array<int, 2> sockets = {
            -1,
            -1,
        };
        ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets.data()), 0);
        CFileDescriptor server{sockets[0]};
        m_socket = CFileDescriptor{sockets[1]};
        m_client = wl_client_create(m_display.get(), server.get());
        ASSERT_NE(m_client, nullptr);
        server.take();

        m_previousCompositor       = std::move(Core::compositor());
        m_previousEventLoop        = std::move(EventLoop::mgr());
        m_previousSeatManager      = std::move(Seat::mgr());
        m_previousPointerManager   = std::move(Pointer::mgr());
        m_previousCursorVisibility = std::move(Pointer::Cursor::visibility());
        m_previousSessionLockMgr   = std::move(SessionLock::mgr());
        m_previousLayoutManager    = std::move(Layout::mgr());
        m_previousMonitorState     = std::move(State::monitorState());
        m_previousEventBus         = std::move(Event::bus());
        m_previousConfig           = std::move(Config::mgr());
        m_previousWatcher          = std::move(Config::watcher());
        m_previousAnimations       = std::move(Animation::mgr());
        m_previousTree             = std::move(Config::animationTree());
        m_previousPresentation     = std::move(PROTO::presentation);
        m_previousCoreCompositor   = std::move(PROTO::compositor);
        m_previousSubcompositor    = std::move(PROTO::subcompositor);
        m_previousFractional       = std::move(PROTO::fractional);
        m_previousSeat             = std::move(PROTO::seat);
        m_previousInputCapture     = std::move(PROTO::inputCapture);
        m_previousLockNotify       = std::move(PROTO::lockNotify);
        m_previousSessionLock      = std::move(PROTO::sessionLock);
        m_previousOutputs          = std::move(PROTO::outputs);
        m_installedGlobals         = true;

        Event::bus()                             = makeUnique<Event::CEventBus>();
        State::monitorState()                    = makeUnique<State::CMonitorStateTracker>();
        Core::compositor()                       = makeUnique<Core::CCompositor>(true);
        Core::compositor()->m_wlDisplay          = m_display.get();
        Core::compositor()->m_wlEventLoop        = wl_display_get_event_loop(m_display.get());
        Core::compositor()->m_explicitConfigPath = "session-lock-damage-test.lua";
        Aquamarine::SBackendImplementationOptions backend;
        backend.backendType             = Aquamarine::AQ_BACKEND_NULL;
        Core::compositor()->m_aqBackend = Aquamarine::CBackend::create({backend}, Aquamarine::SBackendOptions{});
        ASSERT_TRUE(Core::compositor()->m_aqBackend);
        Core::compositor()->m_sessionActive = false;
        Config::Supplementary::Jeremy::flushCachedCfgPath();
        Config::watcher() = makeUnique<Config::CConfigWatcher>();
        Config::mgr()     = makeUnique<Config::Lua::CConfigManager>();
        CConfigValueBase::flushCaches();
        *CConfigValue<Config::INTEGER>("cursor:no_hardware_cursors").ptr() = 1;
        *CConfigValue<Config::BOOL>("cursor:invisible").ptr()              = true;
        Animation::mgr()                                                   = makeUnique<Animation::CHyprAnimationManager>();
        Config::animationTree()                                            = makeUnique<Config::CAnimationTreeController>();
        Layout::mgr()                                                      = makeUnique<Layout::CLayoutManager>();
        EventLoop::mgr()                                                   = makeUnique<EventLoop::CEventLoopManager>(m_display.get(), Core::compositor()->m_wlEventLoop);

        PROTO::presentation           = makeUnique<CPresentationProtocol>(&wp_presentation_interface, 2, "session-lock-test");
        PROTO::compositor             = makeUnique<CWLCompositorProtocol>(&wl_compositor_interface, 6, "session-lock-test-compositor");
        PROTO::subcompositor          = makeUnique<CWLSubcompositorProtocol>(&wl_subcompositor_interface, 1, "session-lock-test-subcompositor");
        PROTO::fractional             = makeUnique<CFractionalScaleProtocol>(&wp_fractional_scale_manager_v1_interface, 1, "session-lock-test-fractional");
        PROTO::seat                   = makeUnique<CWLSeatProtocol>(&wl_seat_interface, 9, "session-lock-test-seat");
        PROTO::inputCapture           = makeUnique<CInputCaptureProtocol>(&hyprland_input_capture_manager_v1_interface, 2, "session-lock-test-input-capture");
        PROTO::lockNotify             = makeUnique<CLockNotifyProtocol>(&hyprland_lock_notifier_v1_interface, 1, "session-lock-test-lock-notify");
        PROTO::sessionLock            = makeUnique<CSessionLockProtocol>(&ext_session_lock_manager_v1_interface, 1, "session-lock-test-session-lock");
        Seat::mgr()                   = makeUnique<Seat::CSeatManager>();
        Pointer::mgr()                = makeUnique<Pointer::CPointerManager>();
        Pointer::Cursor::visibility() = makeUnique<Pointer::Cursor::CVisibilityController>();
        Pointer::Cursor::visibility()->ensureRenderingMode();
        SessionLock::mgr() = makeUnique<SessionLock::CSessionLockManager>();

        m_monitor                    = makeShared<Monitor::CMonitor>(makeShared<CSessionLockDamageTestOutput>());
        m_monitor->m_self            = m_monitor;
        m_monitor->m_id              = 1;
        m_monitor->m_name            = "TEST-1";
        m_monitor->m_enabled         = true;
        m_monitor->m_dpmsStatus      = true;
        m_monitor->m_position        = {0, 0};
        m_monitor->m_size            = {1920, 1080};
        m_monitor->m_pixelSize       = {1920, 1080};
        m_monitor->m_transformedSize = {1920, 1080};
        m_monitor->m_scale           = 1.F;
        m_monitor->m_damage.setSize(m_monitor->m_transformedSize);
        m_monitor->m_damage.rotate();
        Event::bus()->m_events.monitor.added.emit(m_monitor);
        PROTO::outputs[m_monitor->m_name] = makeShared<CWLOutputProtocol>(&wl_output_interface, 4, "session-lock-test-output", m_monitor);

        m_compositorId    = m_nextID++;
        m_subcompositorId = m_nextID++;
        m_sessionLockId   = m_nextID++;
        m_outputId        = m_nextID++;
        PROTO::compositor->bindManager(m_client, nullptr, 6, m_compositorId);
        PROTO::subcompositor->bindManager(m_client, nullptr, 1, m_subcompositorId);
        PROTO::sessionLock->bindManager(m_client, nullptr, 1, m_sessionLockId);
        PROTO::outputs[m_monitor->m_name]->bindManager(m_client, nullptr, 4, m_outputId);
    }

    void TearDown() override {
        m_buffers.clear();
        if (m_display)
            wl_display_destroy_clients(m_display.get());
        m_monitor.reset();
        if (!m_installedGlobals)
            return;

        PROTO::outputs                = std::move(m_previousOutputs);
        SessionLock::mgr()            = std::move(m_previousSessionLockMgr);
        PROTO::sessionLock            = std::move(m_previousSessionLock);
        PROTO::lockNotify             = std::move(m_previousLockNotify);
        PROTO::inputCapture           = std::move(m_previousInputCapture);
        Pointer::Cursor::visibility() = std::move(m_previousCursorVisibility);
        Pointer::mgr()                = std::move(m_previousPointerManager);
        Seat::mgr()                   = std::move(m_previousSeatManager);
        PROTO::seat                   = std::move(m_previousSeat);
        PROTO::subcompositor          = std::move(m_previousSubcompositor);
        PROTO::compositor             = std::move(m_previousCoreCompositor);
        PROTO::fractional             = std::move(m_previousFractional);
        PROTO::presentation           = std::move(m_previousPresentation);
        EventLoop::mgr()              = std::move(m_previousEventLoop);
        Layout::mgr()                 = std::move(m_previousLayoutManager);
        State::monitorState()         = std::move(m_previousMonitorState);
        Animation::mgr()              = std::move(m_previousAnimations);
        Config::animationTree()       = std::move(m_previousTree);
        Config::mgr()                 = std::move(m_previousConfig);
        Config::watcher()             = std::move(m_previousWatcher);
        if (Config::mgr())
            CConfigValueBase::flushCaches();
        Core::compositor() = std::move(m_previousCompositor);
        Event::bus()       = std::move(m_previousEventBus);
        Config::Supplementary::Jeremy::flushCachedCfgPath();
    }

    void request(uint32_t id, uint32_t opcode, std::initializer_list<uint32_t> args = {}) {
        std::vector<uint32_t> message = {
            id,
            sc<uint32_t>((args.size() + 2) * sizeof(uint32_t) << 16) | opcode,
        };
        message.insert(message.end(), args);
        const auto size = message.size() * sizeof(uint32_t);
        ASSERT_EQ(send(m_socket.get(), message.data(), size, MSG_NOSIGNAL), sc<ssize_t>(size));
        ASSERT_EQ(wl_event_loop_dispatch(wl_display_get_event_loop(m_display.get()), 0), 0);
    }

    SP<IHLBuffer> createBuffer(const Vector2D& size) {
        auto buffer                  = makeShared<CSessionLockDamageTestBuffer>();
        auto bufWire                 = makeShared<CWlBuffer>(m_client, 1, m_nextID++);
        buffer->m_resource           = CWLBufferResource::create(bufWire);
        buffer->m_resource->m_buffer = buffer;
        buffer->size                 = size;
        buffer->m_texture            = makeShared<CSessionLockDamageTestTexture>();
        m_buffers.emplace_back(buffer);
        return buffer;
    }

    struct SCreatedLock {
        uint32_t      lockId     = 0;
        uint32_t      surfId     = 0;
        uint32_t      lockSurfId = 0;
        SP<IHLBuffer> buffer;
    };

    SCreatedLock createSessionLock(const Vector2D& bufSize = {}) {
        const uint32_t lockId     = m_nextID++;
        const uint32_t surfId     = m_nextID++;
        const uint32_t lockSurfId = m_nextID++;

        request(m_sessionLockId, 1, {lockId});                // ext_session_lock_manager_v1.lock
        request(m_compositorId, 0, {surfId});                 // wl_compositor.create_surface
        request(lockId, 1, {lockSurfId, surfId, m_outputId}); // ext_session_lock_v1.get_lock_surface
        request(lockSurfId, 1, {1});                          // ext_session_lock_surface_v1.ack_configure

        auto buffer = createBuffer(bufSize == Vector2D{} ? m_monitor->m_size : bufSize);
        request(surfId, 1, {wl_resource_get_id(buffer->m_resource->getResource()), 0, 0}); // wl_surface.attach
        commit(surfId);

        return SCreatedLock{
            .lockId     = lockId,
            .surfId     = surfId,
            .lockSurfId = lockSurfId,
            .buffer     = buffer,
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
        CRegion    actual = takeDamage();
        const auto actExt = actual.getExtents();
        const auto expExt = expected.getExtents();
        EXPECT_TRUE(pixman_region32_equal(actual.pixman(), expected.pixman()))
            << "actual=(" << actExt.x << "," << actExt.y << "," << actExt.w << "," << actExt.h << ") empty=" << actual.empty() << " expected=(" << expExt.x << "," << expExt.y
            << "," << expExt.w << "," << expExt.h << ")";
    }

    wl_client*                 m_client          = nullptr;
    uint32_t                   m_nextID          = 2;
    uint32_t                   m_compositorId    = 0;
    uint32_t                   m_subcompositorId = 0;
    uint32_t                   m_sessionLockId   = 0;
    uint32_t                   m_outputId        = 0;
    PHLMONITOR                 m_monitor;
    std::vector<SP<IHLBuffer>> m_buffers;

  private:
    std::unique_ptr<wl_display, decltype(&wl_display_destroy)> m_display{nullptr, wl_display_destroy};
    CFileDescriptor                                            m_socket;
    bool                                                       m_installedGlobals = false;
    UP<Core::CCompositor>                                      m_previousCompositor;
    UP<EventLoop::CEventLoopManager>                           m_previousEventLoop;
    UP<Seat::CSeatManager>                                     m_previousSeatManager;
    UP<Pointer::CPointerManager>                               m_previousPointerManager;
    UP<Pointer::Cursor::CVisibilityController>                 m_previousCursorVisibility;
    UP<SessionLock::CSessionLockManager>                       m_previousSessionLockMgr;
    UP<Layout::CLayoutManager>                                 m_previousLayoutManager;
    UP<State::CMonitorStateTracker>                            m_previousMonitorState;
    UP<Event::CEventBus>                                       m_previousEventBus;
    UP<Config::IConfigManager>                                 m_previousConfig;
    UP<Config::CConfigWatcher>                                 m_previousWatcher;
    UP<Animation::CHyprAnimationManager>                       m_previousAnimations;
    UP<Config::CAnimationTreeController>                       m_previousTree;
    UP<CPresentationProtocol>                                  m_previousPresentation;
    UP<CWLCompositorProtocol>                                  m_previousCoreCompositor;
    UP<CWLSubcompositorProtocol>                               m_previousSubcompositor;
    UP<CFractionalScaleProtocol>                               m_previousFractional;
    UP<CWLSeatProtocol>                                        m_previousSeat;
    UP<CInputCaptureProtocol>                                  m_previousInputCapture;
    UP<CLockNotifyProtocol>                                    m_previousLockNotify;
    UP<CSessionLockProtocol>                                   m_previousSessionLock;
    std::unordered_map<std::string, SP<CWLOutputProtocol>>     m_previousOutputs;
};

TEST_F(CSessionLockDamageTest, SessionLockSurfacePreservesPartialDamageAndSubsurfaceDamage) {
    *CConfigValue<Config::BOOL>("misc:session_lock_xray").ptr() = false;

    auto lock = createSessionLock();
    // Initial map damages the full monitor.
    expectDamage(CRegion{0, 0, 1920, 1080});

    SessionLock::mgr()->onLockscreenRenderedOnMonitor(m_monitor->m_id);
    ASSERT_TRUE(SessionLock::mgr()->clientLocked());

    // Subsequent commit on ext_session_lock_surface_v1 must preserve partial damage.
    request(lock.surfId, 1, {wl_resource_get_id(lock.buffer->m_resource->getResource()), 0, 0}); // wl_surface.attach
    request(lock.surfId, 2, {10, 20, 30, 15});                                                   // wl_surface.damage
    commit(lock.surfId);
    expectDamage(CRegion{10, 20, 30, 15});

    // A desync subsurface attached to the lock surface must produce partial damage at its position.
    const uint32_t subSurfId = m_nextID++;
    const uint32_t subRoleId = m_nextID++;
    request(m_compositorId, 0, {subSurfId});                            // wl_compositor.create_surface
    request(m_subcompositorId, 1, {subRoleId, subSurfId, lock.surfId}); // wl_subcompositor.get_subsurface
    request(subRoleId, 1, {100, 120});                                  // wl_subsurface.set_position
    request(subRoleId, 5);                                              // wl_subsurface.set_desync
    auto subBuf = createBuffer({80, 40});
    request(subSurfId, 1, {wl_resource_get_id(subBuf->m_resource->getResource()), 0, 0});
    commit(subSurfId);
    takeDamage();

    request(subSurfId, 1, {wl_resource_get_id(subBuf->m_resource->getResource()), 0, 0});
    request(subSurfId, 2, {5, 6, 20, 10});
    commit(subSurfId);
    expectDamage(CRegion{105, 126, 20, 10});

    // Unmapping and destroying the subsurface without Input::mgr() must not crash.
    request(subRoleId, 0); // wl_subsurface.destroy
    takeDamage();

    // With session_lock_xray enabled, lock surface commits must still preserve partial damage.
    *CConfigValue<Config::BOOL>("misc:session_lock_xray").ptr() = true;
    request(lock.surfId, 1, {wl_resource_get_id(lock.buffer->m_resource->getResource()), 0, 0});
    request(lock.surfId, 2, {12, 24, 36, 18});
    commit(lock.surfId);
    expectDamage(CRegion{12, 24, 36, 18});

    // Unlocking must damage the full monitor.
    request(lock.lockId, 2); // ext_session_lock_v1.unlock_and_destroy
    expectDamage(CRegion{0, 0, 1920, 1080});
}

TEST_F(CSessionLockDamageTest, ResizeDestroySyncedSubsurfaceAndScaledOffsetMonitor) {
    // Configure secondary monitor at offset {1920, 0} with 1.5x scale (1280x720 logical -> 1920x1080 px).
    m_monitor->m_position        = {1920, 0};
    m_monitor->m_size            = {1280, 720};
    m_monitor->m_pixelSize       = {1920, 1080};
    m_monitor->m_transformedSize = {1920, 1080};
    m_monitor->m_scale           = 1.5F;
    m_monitor->m_damage.setSize(m_monitor->m_transformedSize);
    m_monitor->m_damage.rotate();

    auto lock = createSessionLock({1280, 720});
    expectDamage(CRegion{0, 0, 1920, 1080});

    // Partial commit on scaled offset monitor must map logical {10, 20, 30, 10} -> pixel {15, 30, 45, 15}.
    request(lock.surfId, 1, {wl_resource_get_id(lock.buffer->m_resource->getResource()), 0, 0});
    request(lock.surfId, 2, {10, 20, 30, 10});
    commit(lock.surfId);
    expectDamage(CRegion{15, 30, 45, 15});

    // Size mismatch (640x360 on 1280x720 monitor) must fall back to full-monitor damage.
    auto smallBuf = createBuffer({640, 360});
    request(lock.surfId, 1, {wl_resource_get_id(smallBuf->m_resource->getResource()), 0, 0});
    commit(lock.surfId);
    expectDamage(CRegion{0, 0, 1920, 1080});

    // Resizing back to full monitor size damages the full monitor and drains buffer damage,
    // so the subsequent partial commit remains partial.
    request(lock.surfId, 1, {wl_resource_get_id(lock.buffer->m_resource->getResource()), 0, 0});
    commit(lock.surfId);
    expectDamage(CRegion{0, 0, 1920, 1080});

    request(lock.surfId, 1, {wl_resource_get_id(lock.buffer->m_resource->getResource()), 0, 0});
    request(lock.surfId, 2, {20, 40, 10, 20});
    commit(lock.surfId);
    expectDamage(CRegion{30, 60, 15, 30});

    // Synchronized subsurface reposition must damage old and new subsurface areas on parent commit.
    const uint32_t syncSurfId = m_nextID++;
    const uint32_t syncRoleId = m_nextID++;
    request(m_compositorId, 0, {syncSurfId});
    request(m_subcompositorId, 1, {syncRoleId, syncSurfId, lock.surfId});
    request(syncRoleId, 1, {100, 100}); // wl_subsurface.set_position(100, 100), sync by default
    auto syncBuf = createBuffer({40, 20});
    request(syncSurfId, 1, {wl_resource_get_id(syncBuf->m_resource->getResource()), 0, 0});
    commit(syncSurfId);
    commit(lock.surfId);
    takeDamage();

    request(syncRoleId, 1, {200, 150});
    commit(lock.surfId);
    const CRegion moveDamage = takeDamage();
    EXPECT_FALSE(moveDamage.empty());
    // Must not damage the whole monitor; must cover both old (~150,150) and new (~300,225) scaled areas.
    EXPECT_FALSE(pixman_region32_equal(moveDamage.pixman(), CRegion{0, 0, 1920, 1080}.pixman()));
    EXPECT_TRUE(moveDamage.containsPoint({160, 160}));
    EXPECT_TRUE(moveDamage.containsPoint({310, 235}));

    // Destroying the lock surface without unlocking must damage the full monitor.
    request(lock.lockSurfId, 0); // ext_session_lock_surface_v1.destroy
    expectDamage(CRegion{0, 0, 1920, 1080});
}
