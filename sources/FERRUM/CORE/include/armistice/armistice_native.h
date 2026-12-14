/*
 * ARMISTICE NATIVE -- Win32 native-message facilities
 * Snap-Layouts hover (WM_NCHITTEST -> HTMAXBUTTON) + taskbar progress
 * (ITaskbarList3). All HWND / native-message code for the fleet lives
 * in this one TU; everything degrades to a silent no-op off-Windows.
 *
 * NB deliberately ABSENT: WM_DPICHANGED handling. Qt 6 runs
 * PerMonitorV2-aware and processes that message itself -- an app-side
 * handler would fight Qt's. (Verified decision 2026-06-11; if a
 * cross-monitor drag ever shows stale scaling, look at Qt's rounding
 * policy first, not here.)
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Motor Primus
 */

#ifndef ARMISTICE_NATIVE_H
#define ARMISTICE_NATIVE_H

#include <QMainWindow>

namespace Armistice {
namespace Native {

/* Install the fleet's app-global native event filter (once) and
 * register this window with it. Gives the window's maximize button a
 * real HTMAXBUTTON hit-test identity, which is what makes the Win11
 * Snap-Layouts flyout appear on hover. Called from
 * armisticeFramelessSetup(); apps never call this directly. */
void installWindowIntegration(QMainWindow* window);

/* Taskbar progress on the app's taskbar icon. percent 0..100.
 * None clears; Indeterminate shows the marquee pulse. Safe to call
 * every frame -- cheap COM call, cached interface. */
enum class TaskbarState { None, Normal, Paused, Error, Indeterminate };
void setTaskbarProgress(QWidget* window, int percent,
                        TaskbarState state = TaskbarState::Normal);

}  // namespace Native
}  // namespace Armistice

#endif
