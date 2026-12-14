/*
 * ARMISTICE NATIVE -- Implementation
 * One QAbstractNativeEventFilter for the whole app + ITaskbarList3.
 *
 * The Snap-Layouts dance: returning HTMAXBUTTON from WM_NCHITTEST puts
 * the maximize button in non-client territory, so Qt mouse events STOP
 * arriving there. The filter therefore also drives the button's visuals
 * (hover glide, press, click) from the WM_NC* message stream. Apps with
 * their own nativeEvent() WM_NCHITTEST handlers (egregore, aranea,
 * ananke, primordium, vitreous) are unaffected: this filter claims ONLY
 * the max-button rect and yields everything else, and app handlers run
 * after app-global filters for whatever we didn't consume.
 */

#ifdef _WIN32
#define NOMINMAX
#endif

#include "armistice/armistice_native.h"
#include "armistice/armistice_chrome.h"

#ifdef _WIN32

#include <QAbstractNativeEventFilter>
#include <QApplication>
#include <QHash>
#include <QPointer>
#include <QTimer>
#include <QWindow>

#include <windows.h>
#include <windowsx.h>
#include <shobjidl.h>
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "user32.lib")

namespace Armistice {
namespace Native {

namespace {

ArmisticeTitleBar* titleBarOf(QMainWindow* win) {
    return win ? win->findChild<ArmisticeTitleBar*>() : nullptr;
}


/* Resolve the fleet window for an HWND LIVE, every message. The first
 * version kept an HWND->window registry filled at setup time -- but Qt
 * RECREATES a top-level's platform window when a QOpenGLWidget enters
 * the hierarchy (native-child enforcement), so every GL-viewport app's
 * registered HWND went stale: the filter missed its messages and posted
 * HTMAXBUTTON clicks fell through to DefWindowProc's MODAL maximize
 * handling on a frameless window (the 2026-06-11 gauntlet hangs).
 * QWidget::find(WId) tracks recreation; the dynamic property scopes the
 * filter to windows that opted in via armisticeFramelessSetup. */
QMainWindow* fleetWindowOf(HWND hwnd) {
    QWidget* w = QWidget::find(reinterpret_cast<WId>(hwnd));
    if (!w || !w->property("_armistice_frameless_setup").toBool())
        return nullptr;
    return qobject_cast<QMainWindow*>(w);
}

/* The max button's rect in PHYSICAL screen px. Frameless window =>
 * client origin == window origin, so GetWindowRect + logical-rect *
 * per-window DPI scale is exact. */
RECT maxButtonPhysRect(HWND hwnd, ArmisticeTitleBar* tb) {
    RECT out{0, 0, 0, 0};
    const QRect local = tb->maxButtonRectInWindow();
    if (local.isEmpty()) return out;
    RECT wr;
    if (!GetWindowRect(hwnd, &wr)) return out;
    const qreal s = GetDpiForWindow(hwnd) / 96.0;
    out.left   = wr.left + LONG(local.left() * s);
    out.top    = wr.top  + LONG(local.top() * s);
    out.right  = wr.left + LONG((local.right() + 1) * s);
    out.bottom = wr.top  + LONG((local.bottom() + 1) * s);
    return out;
}

class FleetNativeFilter : public QAbstractNativeEventFilter {
public:
    bool nativeEventFilter(const QByteArray& eventType, void* message,
                           qintptr* result) override {
        if (eventType != "windows_generic_MSG") return false;
        MSG* msg = static_cast<MSG*>(message);
        /* CRITICAL: `result` is NULL for QUEUED messages. Qt invokes
           native filters from two sites -- the wndproc (sent messages,
           valid result pointer) and the event dispatcher's message
           loop (queued messages: ALL real mouse input, PostMessage),
           where it passes result = nullptr. An unguarded `*result =`
           write here access-violated the whole fleet on expand
           (2026-06-11, c0000005 at armistice_native.cpp:154 -- found
           via /Zi + llvm-symbolizer; synthetic SendMessage probes
           could not reproduce it because SENT messages take the
           wndproc path with a valid pointer). Guard every write. */

        QMainWindow* win = fleetWindowOf(msg->hwnd);
        if (!win) return false;

        auto clearMaxPress = [win]() {
            const bool wasPressed =
                win->property("_arm_nc_max_pressed").toBool();
            win->setProperty("_arm_nc_max_pressed", false);
            if (auto* tb = titleBarOf(win)) {
                if (auto* btn = tb->maxButton()) btn->ncSetPressed(false);
            }
            return wasPressed;
        };

        switch (msg->message) {

        case WM_NCHITTEST: {
            ArmisticeTitleBar* tb = titleBarOf(win);
            if (!tb) return false;
            const RECT br = maxButtonPhysRect(msg->hwnd, tb);
            if (br.right <= br.left) return false;
            const POINT pt{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
            if (pt.x >= br.left && pt.x < br.right &&
                pt.y >= br.top  && pt.y < br.bottom) {
                if (result) *result = HTMAXBUTTON;   // Win11 Snap flyout
                return true;
            }
            return false;   // everything else: Qt + app handlers proceed
        }

        case WM_NCMOUSEMOVE: {
            const bool over = (msg->wParam == HTMAXBUTTON);
            /* A non-client drag that leaves the maximize hit target is a
             * cancelled activation. Clear the synthetic Qt down-state now;
             * Windows may later report the button-up with a different hit
             * code (or only send capture/cancel messages). */
            if (!over && win->property("_arm_nc_max_pressed").toBool())
                clearMaxPress();
            if (over != win->property("_arm_nc_hovered").toBool()) {
                win->setProperty("_arm_nc_hovered", over);
                if (auto* tb = titleBarOf(win))
                    if (auto* btn = tb->maxButton()) btn->ncSetHovered(over);
            }
            return false;
        }

        /* Cursor re-entering client territory (or leaving the window)
         * won't always deliver NCMOUSELEAVE without TrackMouseEvent --
         * clear the hover on the first client-area move too. */
        case WM_MOUSEMOVE:
        case WM_NCMOUSELEAVE: {
            if (win->property("_arm_nc_max_pressed").toBool())
                clearMaxPress();
            if (win->property("_arm_nc_hovered").toBool()) {
                win->setProperty("_arm_nc_hovered", false);
                if (auto* tb = titleBarOf(win))
                    if (auto* btn = tb->maxButton()) btn->ncSetHovered(false);
            }
            return false;
        }

        case WM_NCLBUTTONDOWN:
            if (msg->wParam == HTMAXBUTTON) {
                win->setProperty("_arm_nc_max_pressed", true);
                if (auto* tb = titleBarOf(win))
                    if (auto* btn = tb->maxButton()) btn->ncSetPressed(true);
                if (result) *result = 0;
                return true;   // eat it -- default would run its own loop
            }
            clearMaxPress();
            return false;

        case WM_NCLBUTTONUP: {
            const bool activate =
                msg->wParam == HTMAXBUTTON
                && win->property("_arm_nc_max_pressed").toBool();
            const bool consumed = clearMaxPress();
            if (activate) {
                if (auto* tb = titleBarOf(win)) {
                    if (auto* btn = tb->maxButton()) {
                        /* DEFER the click out of the message callback.
                           Running maximize() synchronously here means
                           grab() + processEvents() + showMaximized()
                           execute INSIDE WM_NCLBUTTONUP handling --
                           re-entrant window-state dispatch inside the
                           wndproc, which crashed the fleet on expand
                           (2026-06-11, c0000005 in asterion/alembic).
                           Every serious custom-titlebar implementation
                           (Terminal, Chromium) posts the action back to
                           the event loop; so do we. */
                        QPointer<AlchemicalButton> guard(btn);
                        QTimer::singleShot(0, btn, [guard]() {
                            if (guard) guard->ncClick();
                        });
                    }
                }
                if (result) *result = 0;
                return true;
            }
            /* Eat a release that belongs to a cancelled maximize press so
             * DefWindowProc cannot reinterpret the tail of our gesture. */
            if (consumed) {
                if (result) *result = 0;
                return true;
            }
            return false;
        }

        case WM_LBUTTONUP:
        case WM_CANCELMODE:
        case WM_CAPTURECHANGED:
        case WM_KILLFOCUS:
            clearMaxPress();
            return false;

        }
        return false;
    }
};

void ensureFilterInstalled() {
    static FleetNativeFilter* filter = nullptr;
    if (!filter) {
        filter = new FleetNativeFilter;
        qApp->installNativeEventFilter(filter);
    }
}

ITaskbarList3* taskbar() {
    static ITaskbarList3* tb = []() -> ITaskbarList3* {
        /* Qt has usually initialized COM already; tolerate S_FALSE /
           RPC_E_CHANGED_MODE -- we only need *a* live apartment. */
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        ITaskbarList3* t = nullptr;
        if (FAILED(CoCreateInstance(CLSID_TaskbarList, nullptr,
                                    CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&t))))
            return nullptr;
        if (t && FAILED(t->HrInit())) { t->Release(); return nullptr; }
        return t;
    }();
    return tb;
}

}  // namespace

void installWindowIntegration(QMainWindow* window) {
    if (!window) return;
    /* No per-window registration needed: the filter resolves windows
       live via QWidget::find + the _armistice_frameless_setup property
       (set by armisticeFramelessSetup before this call), which tracks
       Qt's platform-window recreation. Just make sure the app-global
       filter exists. */
    ensureFilterInstalled();
}

void setTaskbarProgress(QWidget* window, int percent, TaskbarState state) {
    ITaskbarList3* tb = taskbar();
    if (!tb || !window || !window->windowHandle()) return;
    HWND hwnd = reinterpret_cast<HWND>(window->windowHandle()->winId());

    TBPFLAG flag = TBPF_NORMAL;
    bool withValue = true;
    switch (state) {
        case TaskbarState::None:          flag = TBPF_NOPROGRESS;    withValue = false; break;
        case TaskbarState::Indeterminate: flag = TBPF_INDETERMINATE; withValue = false; break;
        case TaskbarState::Paused:        flag = TBPF_PAUSED;        break;
        case TaskbarState::Error:         flag = TBPF_ERROR;         break;
        case TaskbarState::Normal:        flag = TBPF_NORMAL;        break;
    }
    tb->SetProgressState(hwnd, flag);
    if (withValue)
        tb->SetProgressValue(hwnd, ULONGLONG(qBound(0, percent, 100)), 100ULL);
}

}  // namespace Native
}  // namespace Armistice

#else  // !_WIN32 -- silent no-ops

namespace Armistice {
namespace Native {
void installWindowIntegration(QMainWindow*) {}
void setTaskbarProgress(QWidget*, int, TaskbarState) {}
}  // namespace Native
}  // namespace Armistice

#endif
