/*
 * ARMISTICE STARTUP TRACE -- opt-in first-frame phase instrumentation.
 *
 * The trace is completely dormant unless ARMISTICE_STARTUP_TRACE names an
 * output file.  Shared chrome records launcher/dashboard first-show and
 * first-paint phases; applications may add durable phase names such as
 * payload_requested or first_data with markStartupPhase().
 *
 * ARMISTICE Protocol // FERRUM / CORE
 */
#pragma once

#include <QString>

class QWidget;

namespace Armistice {

enum class StartupSurface {
    Launcher,
    Dashboard,
};

// Cached process-environment gate.  The disabled path performs one cached
// environment check, installs no event filter, retains no trace state, and
// writes nothing.
bool startupTraceEnabled() noexcept;

// Observe the first Show and Paint events for one launcher/dashboard surface.
// The widget owns the installed filter, so no explicit teardown is required.
void installStartupTrace(QWidget* widget, StartupSurface surface);

// Record the first occurrence of an application-specific phase.  Phase names
// must be lowercase snake_case ([a-z][a-z0-9_]{0,63}); later duplicates are
// ignored so a retry cannot overwrite the true first occurrence.
void markStartupPhase(const QString& phase);

}  // namespace Armistice
