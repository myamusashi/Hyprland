#include "Damage.hpp"
#include "SurfaceDamage.hpp"
#include "../config/ConfigValue.hpp"
#include "../debug/log/Logger.hpp"
#include "../desktop/view/LayerSurface.hpp"
#include "../desktop/view/Popup.hpp"
#include "../desktop/view/Subsurface.hpp"
#include "../desktop/view/WLSurface.hpp"
#include "../desktop/view/window/Window.hpp"
#include "../desktop/view/window/WindowEffectsController.hpp"
#include "../desktop/view/window/WindowPresentation.hpp"
#include "Monitor.hpp"
#include "../protocols/core/Compositor.hpp"
#include "../state/MonitorState.hpp"
#include <vector>

using namespace Desktop::View;

struct SSessionLockVisibilityEntry {
    uint64_t                                token = 0;
    Monitor::Damage::SSessionLockVisibility visibility;
};

static uint64_t                                       g_nextSessionLockVisibilityToken = 0;
static std::vector<SSessionLockVisibilityEntry>       g_sessionLockVisibilities;

static const Monitor::Damage::SSessionLockVisibility* activeSessionLockVisibility() {
    if (g_sessionLockVisibilities.empty())
        return nullptr;
    return &g_sessionLockVisibilities.back().visibility;
}

uint64_t Monitor::Damage::registerSessionLockVisibility(SSessionLockVisibility visibility) {
    const uint64_t token = ++g_nextSessionLockVisibilityToken;
    g_sessionLockVisibilities.push_back({.token = token, .visibility = std::move(visibility)});
    return token;
}

void Monitor::Damage::unregisterSessionLockVisibility(uint64_t token) {
    std::erase_if(g_sessionLockVisibilities, [token](const auto& entry) { return entry.token == token; });
}

bool Monitor::Damage::isWorkspaceHiddenBySessionLock() {
    static auto PSESSIONLOCKXRAY = CConfigValue<Config::BOOL>("misc:session_lock_xray");
    const auto* VIS              = activeSessionLockVisibility();

    if (!VIS || !VIS->isSessionLocked || !VIS->isLockBlockingWorkspace || !VIS->isSessionLocked() || *PSESSIONLOCKXRAY)
        return false;

    return VIS->isLockBlockingWorkspace();
}

bool Monitor::Damage::isLayerHiddenBySessionLock(PHLLS pLayer) {
    const auto* VIS = activeSessionLockVisibility();
    if (!pLayer || !VIS || !VIS->isSessionLocked || !VIS->isSessionLocked())
        return false;

    if (pLayer->m_ruleApplicator->aboveLock().valueOrDefault()) {
        const auto PMONITOR = pLayer->m_monitor.lock();
        return !PMONITOR || !VIS->hasLockSurfaceForMonitor || !VIS->hasLockSurfaceForMonitor(PMONITOR->m_id);
    }

    return isWorkspaceHiddenBySessionLock();
}

bool Monitor::Damage::isViewHiddenBySessionLock(SP<Desktop::View::IView> view) {
    const auto* VIS = activeSessionLockVisibility();
    if (!view || !VIS || !VIS->isSessionLocked || !VIS->isSessionLocked())
        return false;

    switch (view->type()) {
        case VIEW_TYPE_WINDOW: return isWorkspaceHiddenBySessionLock();
        case VIEW_TYPE_LAYER_SURFACE: return isLayerHiddenBySessionLock(CLayerSurface::fromView(view));
        case VIEW_TYPE_POPUP: {
            const auto POPUP = CPopup::fromView(view);
            if (!POPUP)
                return false;
            if (POPUP->windowOwner())
                return isWorkspaceHiddenBySessionLock();
            if (const auto LAYER = POPUP->layerOwner(); LAYER)
                return isLayerHiddenBySessionLock(LAYER);
            return false;
        }
        case VIEW_TYPE_SUBSURFACE: {
            const auto SUBSURFACE = CSubsurface::fromView(view);
            if (!SUBSURFACE)
                return false;
            return isViewHiddenBySessionLock(SUBSURFACE->ownerView());
        }
        case VIEW_TYPE_LOCK_SCREEN: return false;
    }

    return false;
}

void Monitor::Damage::surface(SP<CWLSurfaceResource> pSurface, double x, double y, double scale) {
    if (!pSurface)
        return; // wut?

    const auto WLSURF = Desktop::View::CWLSurface::fromResource(pSurface);
    if (!WLSURF) {
        LOG(Log::ERR, "BUG THIS: No CWLSurface for surface in damageSurface!!!");
        return;
    }

    if (isViewHiddenBySessionLock(WLSURF->view())) {
        pSurface->m_current.accumulateBufferDamage();
        return;
    }

    const auto SURFACE_BOX = WLSURF->getSurfaceBoxGlobal();

    // hack: schedule frame events
    if (!pSurface->m_current.callbacks.empty() && SURFACE_BOX && !SURFACE_BOX->empty()) {
        for (auto const& m : State::monitorState()->monitors()) {
            if (!m->m_output)
                continue;

            if (SURFACE_BOX->overlaps(m->logicalBox()))
                m->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_NEEDS_FRAME);
        }
    }

    CRegion damage = WLSURF->computeDamage(SURFACE_BOX);
    if (damage.empty())
        return;

    if (scale != 1.0)
        damage.scale(scale);

    Vector2D position = {x, y};
    if (const auto SUBSURFACE = Desktop::View::CSubsurface::fromView(WLSURF->view())) {
        const auto PROJECTION = SUBSURFACE->renderScale();
        if (PROJECTION != Vector2D{1, 1}) {
            // Match the window-local offset and size used by CSurfacePassElement.
            position += SUBSURFACE->coordsRelativeToParent() * (PROJECTION - Vector2D{1, 1});
            damage.scale(PROJECTION);
            clipSurfaceDamage(damage, pSurface->m_current.size * PROJECTION);
        }
    }
    const auto EXTENTS = damage.getExtents().translate(position);

    for (auto const& m : State::monitorState()->monitors()) {
        if (!m->m_output)
            continue;
        if (!EXTENTS.overlaps(m->logicalBox()))
            continue;

        m->addDamage(surfaceDamageToPixels(damage, position - m->m_position, m->m_scale));
    }

    static auto PLOGDAMAGE = CConfigValue<Config::BOOL>("debug:log_damage");

    if (*PLOGDAMAGE)
        LOG(Log::DEBUG, "Damage: Surface (extents): xy: {}, {} wh: {}, {}", EXTENTS.x, EXTENTS.y, EXTENTS.w, EXTENTS.h);
}

void Monitor::Damage::window(PHLWINDOW pWindow, bool forceFull) {
    if (isWorkspaceHiddenBySessionLock())
        return;

    CBox       windowBox        = pWindow->getFullWindowBoundingBox();
    const auto PWINDOWWORKSPACE = pWindow->presentation().workspace();
    if (PWINDOWWORKSPACE && PWINDOWWORKSPACE->m_renderOffset->isBeingAnimated() && !(pWindow->m_state & WINDOW_STATE_PINNED))
        windowBox.translate(PWINDOWWORKSPACE->m_renderOffset->value());
    windowBox.translate(pWindow->presentation().floatingOffset());
    windowBox = pWindow->effects().transformBoxForDamage(windowBox);

    for (auto const& m : State::monitorState()->monitors()) {
        if (forceFull || pWindow->presentation().visibleOn(m)) { // only damage if window is rendered on monitor
            CBox fixedDamageBox = {windowBox.x - m->m_position.x, windowBox.y - m->m_position.y, windowBox.width, windowBox.height};
            fixedDamageBox.scale(m->m_scale).round();
            m->addDamage(fixedDamageBox);
        }
    }

    static auto PLOGDAMAGE = CConfigValue<Config::BOOL>("debug:log_damage");

    if (*PLOGDAMAGE)
        LOG(Log::DEBUG, "Damage: Window ({}): xy: {}, {} wh: {}, {}", pWindow->metadata().title(), windowBox.x, windowBox.y, windowBox.width, windowBox.height);
}

void Monitor::Damage::monitor(PHLMONITOR pMonitor) {
    if (!pMonitor || pMonitor->isMirror())
        return;

    CBox fullBox = {0, 0, INT16_MAX, INT16_MAX};
    pMonitor->addDamage(fullBox);

    static auto PLOGDAMAGE = CConfigValue<Config::BOOL>("debug:log_damage");

    if (*PLOGDAMAGE)
        LOG(Log::DEBUG, "Damage: Monitor {}", pMonitor->m_name);
}

void Monitor::Damage::box(const CBox& box, bool skipFrameSchedule) {
    for (auto const& m : State::monitorState()->monitors()) {
        if (m->isMirror())
            continue; // don't damage mirrors traditionally

        if (!skipFrameSchedule) {
            CBox monitorBox = box.copy().translate(-m->m_position).scale(m->m_scale).round();
            m->addDamage(monitorBox);
        }
    }

    static auto PLOGDAMAGE = CConfigValue<Config::BOOL>("debug:log_damage");

    if (*PLOGDAMAGE)
        LOG(Log::DEBUG, "Damage: Box: xy: {}, {} wh: {}, {}", box.x, box.y, box.w, box.h);
}

void Monitor::Damage::region(const CRegion& rg) {
    rg.forEachRect([](const auto& RECT) { box(CBox{RECT.x1, RECT.y1, RECT.x2 - RECT.x1, RECT.y2 - RECT.y1}); });
}

void Monitor::Damage::mirrorsWith(PHLMONITOR pMonitor, const CRegion& pRegion) {
    for (auto const& mirror : pMonitor->m_mirrors) {
        const auto monitor = mirror.lock();
        if (!monitor)
            continue;

        // transform the damage here, so it won't get clipped by the monitor damage ring
        CRegion transformed{pRegion};

        // we want to transform to the same box as in CHyprOpenGLImpl::renderMirrored
        double scale  = std::min(monitor->m_transformedSize.x / pMonitor->m_transformedSize.x, monitor->m_transformedSize.y / pMonitor->m_transformedSize.y);
        CBox   monbox = {0, 0, pMonitor->m_transformedSize.x * scale, pMonitor->m_transformedSize.y * scale};
        monbox.x      = (monitor->m_transformedSize.x - monbox.w) / 2;
        monbox.y      = (monitor->m_transformedSize.y - monbox.h) / 2;

        transformed.scale(scale);
        transformed.translate(Vector2D(monbox.x, monbox.y));

        monitor->addDamage(transformed);
        monitor->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_DAMAGE);
    }
}
