#pragma once

#include "../desktop/DesktopTypes.hpp"
#include "../helpers/math/Math.hpp"
#include <cstdint>
#include <functional>
#include <optional>

class CWLSurfaceResource;

namespace Desktop::View {
    class IView;
}

namespace Monitor::Damage {
    struct SSessionLockVisibility {
        const void*                         owner = nullptr;
        std::function<bool()>               isSessionLocked;
        std::function<bool()>               isLockBlockingWorkspace;
        std::function<bool(uint64_t monId)> hasLockSurfaceForMonitor;
    };

    void setSessionLockVisibility(SSessionLockVisibility visibility);
    void clearSessionLockVisibility(const void* owner);
    bool isWorkspaceHiddenBySessionLock();
    bool isLayerHiddenBySessionLock(PHLLS pLayer);
    bool isViewHiddenBySessionLock(SP<Desktop::View::IView> view);

    void monitor(PHLMONITOR pMonitor);
    void window(PHLWINDOW pWindow, bool forceFull = false);
    // skipFrameSchedule skips the damage entirely, as adding damage always schedules a frame
    void box(const CBox& box, bool skipFrameSchedule = false);
    void region(const CRegion& rg);
    void regionDiff(const CRegion& oldRegion, const CRegion& newRegion, const CBox& surfaceBox, const Vector2D& scale = {1.0, 1.0},
                    const std::optional<CBox>& clipBox = std::nullopt, PHLMONITOR targetMonitor = nullptr);
    void backgroundEffect(SP<Desktop::View::CWLSurface> hlSurface, const CRegion& oldBlurRegion, const CRegion& newBlurRegion, bool hadBackgroundEffect, bool destroyed);
    void hyprlandSurfaceVisibleRegion(SP<Desktop::View::CWLSurface> surface, const CRegion& prevVisibleRegion, const CRegion& newVisibleRegion, bool forceFullDamage);
    void surface(SP<CWLSurfaceResource> pSurface, double x, double y, double scale = 1.0);
    void mirrorsWith(PHLMONITOR pMonitor, const CRegion& pRegion);
}
