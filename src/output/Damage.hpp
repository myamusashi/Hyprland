#pragma once

#include "../desktop/DesktopTypes.hpp"
#include "../helpers/math/Math.hpp"
#include <cstdint>
#include <functional>

class CWLSurfaceResource;

namespace Desktop::View {
    class IView;
}

namespace Monitor::Damage {
    struct SSessionLockVisibility {
        std::function<bool()>               isSessionLocked;
        std::function<bool()>               isLockBlockingWorkspace;
        std::function<bool(uint64_t monId)> hasLockSurfaceForMonitor;
    };

    uint64_t registerSessionLockVisibility(SSessionLockVisibility visibility);
    void     unregisterSessionLockVisibility(uint64_t token);
    bool     isWorkspaceHiddenBySessionLock();
    bool     isLayerHiddenBySessionLock(PHLLS pLayer);
    bool     isViewHiddenBySessionLock(SP<Desktop::View::IView> view);

    void     monitor(PHLMONITOR pMonitor);
    void     window(PHLWINDOW pWindow, bool forceFull = false);
    // skipFrameSchedule skips the damage entirely, as adding damage always schedules a frame
    void box(const CBox& box, bool skipFrameSchedule = false);
    void region(const CRegion& rg);
    void surface(SP<CWLSurfaceResource> pSurface, double x, double y, double scale = 1.0);
    void mirrorsWith(PHLMONITOR pMonitor, const CRegion& pRegion);
}
