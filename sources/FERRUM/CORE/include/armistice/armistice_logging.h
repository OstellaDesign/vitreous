/*
 * ARMISTICE LOGGING -- Grimoire Logger
 * Structured logging to console + rotating file in .GNOSIS/{identity}/.
 * Port of armistice_bootstrap.py init_grimoire().
 *
 * Usage:
 *   Armistice::Logger::init("ANANKE");
 *   LOG_INFO("Render complete: %d entities", count);
 *   LOG_WARN("Missing texture: %s", path);
 *   LOG_ERR("Fatal: division by zero");
 *
 * Thread safety:
 *   All public API is safe to call from any thread. State lives in a
 *   function-local static (Meyers singleton) so construction order
 *   across translation units is well-defined even if a static
 *   initializer in another TU happens to invoke LOG_* before main().
 *
 * AUTHOR: Star Seeker
 */

#ifndef ARMISTICE_LOGGING_H
#define ARMISTICE_LOGGING_H

#include <QString>

namespace Armistice {

class Logger {
public:
    // Named LV_* to dodge Win32 macros: <wingdi.h> defines ERROR as 0,
    // which wrecks `Logger::ERROR` once Windows headers transitively
    // arrive. Keep these short so log sites stay readable.
    enum Level { LV_DEBUG, LV_INFO, LV_WARNING, LV_ERROR };

    // Initialize logger for an app identity. Creates log dir + file.
    // Idempotent: subsequent calls are no-ops. Safe to call from multiple
    // threads -- the first call wins.
    static void init(const QString& appIdentity);

    // Initialize in an explicit absolute directory containing grimoire.log.
    // No identity subdirectory is appended. Empty, relative or unavailable
    // destinations leave logging console-only; they never fall back to the
    // canonical tree or current directory. First-call-wins also applies here.
    static void init(const QString& appIdentity,
                     const QString& absoluteLogDirectory);

    // Flush and close the log file. Called automatically at process exit
    // via the static destructor; expose for tests and clean shutdown
    // paths that want the log flushed before leaving main(). Clears the file
    // destination so a later init can recover; preserves the minimum level.
    static void shutdown();

    // Log at level. `file` / `line` may be nullptr / 0 if no site info.
    static void log(Level level, const char* file, int line, const QString& msg);

    // Convenience (no file/line).
    static void debug(const QString& msg)   { log(LV_DEBUG,   nullptr, 0, msg); }
    static void info(const QString& msg)    { log(LV_INFO,    nullptr, 0, msg); }
    static void warning(const QString& msg) { log(LV_WARNING, nullptr, 0, msg); }
    static void error(const QString& msg)   { log(LV_ERROR,   nullptr, 0, msg); }

    // Path to current log file, or empty if not initialized / file failed.
    static QString logPath();

    // Set minimum level (default: INFO). Lock-free read on the hot path.
    static void setMinLevel(Level level);
};

}  // namespace Armistice

// Convenience macros with file/line. Variadic: first arg is a printf-
// style format string, remainder are substituted via QString::asprintf.
// Passing a single string literal works because asprintf with no format
// specifiers just returns the literal. Bare QStrings still need an
// explicit `.toUtf8().constData()` with a "%s" -- but callers almost
// always want formatting anyway.
// Root-qualified ::Armistice::Logger -- prevents ADL from resolving the
// Armistice:: prefix to a nested ::oracle::Armistice (etc.) when a LOG_*
// macro fires inside a using-namespace or namespace-scoped context.
#define LOG_DEBUG(...) ::Armistice::Logger::log(::Armistice::Logger::LV_DEBUG,   __FILE__, __LINE__, QString::asprintf(__VA_ARGS__))
#define LOG_INFO(...)  ::Armistice::Logger::log(::Armistice::Logger::LV_INFO,    __FILE__, __LINE__, QString::asprintf(__VA_ARGS__))
#define LOG_WARN(...)  ::Armistice::Logger::log(::Armistice::Logger::LV_WARNING, __FILE__, __LINE__, QString::asprintf(__VA_ARGS__))
#define LOG_ERR(...)   ::Armistice::Logger::log(::Armistice::Logger::LV_ERROR,   __FILE__, __LINE__, QString::asprintf(__VA_ARGS__))

#endif
