/*
 * ARMISTICE BOOTSTRAP -- Configuration, Sacred Constants, Identity System
 * Port of armistice_bootstrap.py: config loading, GRADUS_ALCHYMIAE,
 * hash diviner, sacred constant definitions.
 *
 * This is Layer 0 -- everything else depends on this.
 *
 * AUTHOR: Star Seeker
 */

#ifndef ARMISTICE_BOOTSTRAP_H
#define ARMISTICE_BOOTSTRAP_H

#include <QString>
#include <QColor>
#include <QMap>
#include <QPair>
#include "armistice/armistice_paths.h"

namespace Armistice {

// Configure the stable Windows presentation path used by QtWebEngine apps.
// Call this before constructing QApplication. The optional
// ARMISTICE_WEBENGINE_SOFTWARE_TEST=1 adds --disable-gpu only for the
// deterministic offscreen regression; arbitrary flag injection is rejected.
void configureWebEngineGraphics();

// ── Grand Codex Enumeration ─────────────────────────────────────────────
// Every entity-list .txt file the grand codex spans, paired with the
// pillar tag the caller should attach to each loaded entity.
//
// NAMING CONVENTION (enforced at the macrocosm tier):
//   <Name>.txt               -- prose / narrative (human-readable)
//   <Name>_Coordinates.txt   -- machine-readable #define ALPHA/MU/EPS
//
// Microcosms ship one <Name>.txt per subdir (no prose counterpart) and
// are picked up directly. Past bug this prevents: codex_load only
// parses the #define format, so a prose .txt loads zero entities with
// no error. The suffix makes the machine-readable doc self-identifying.
//
// Paths walked:
//   CANON        CODEX/Translexicon.txt                    (pinned)
//   APOCRYPHA    CODEX/ARTIFACTS/MACROCOSM/APOCRYPHA/Apocrypha_Coordinates.txt
//   AUREUM       CODEX/ARTIFACTS/MACROCOSM/AUREUM/Aureum_Coordinates.txt
//   APOPHATICON  CODEX/ARTIFACTS/MACROCOSM/APOPHATICON/APOPHATICON_Coordinates.txt
//   MICROCOSMs   CODEX/ARTIFACTS/MICROCOSM/<NAME>/<Name>.txt
//
// Non-existent paths skipped. Shared by Hermes's EntityPicker and
// Egregore's EntityBrowser so both apps see the same entity universe.
struct CodexSource {
    QString path;
    QString pillar;   // "CANON", "APOCRYPHA", "AUREUM", "APOPHATICON",
                      // or "MICROCOSM:<name>"
};

QList<CodexSource> grandCodexSources();

// Concatenate every file grandCodexSources() returns into a single
// text file at `outPath`. The result is a valid Translexicon-format
// document (`// [TAG] NAME` + `#define ALPHA/MU/EPS/ZOOM`) that any
// `codex_load` caller can consume -- lets forge.exe see the full
// entity universe (APOCRYPHA, AUREUM, APOPHATICON, microcosms) not
// just CANON. Returns true on success. Creates parent dirs as needed.
bool compileGrandCodex(const QString& outPath);

// ── Sacred Constants (Mathematica Liber III) ────────────────────────────
//
// Δ (DELTA) is a dual-valued structural constant:
//   Δ_pura    = 0.011503   (phi - H_DECAY; the pristine golden-persistence gap)
//   Δ_operans = 0.012000   (rounded working value used by engine / phase formulas)
// DELTA_ENT below is the *pura* value. Apps that need engine-operational
// Δ should use 0.0120 explicitly -- don't round this one.
//
// UNITY is DEMOTED as of 2026-04-08 (Three Pillars discovery). It is an
// external coupling artifact (R_gas * Δ) with units baked in, not a universal
// sacred constant. Retained as a named constant for legacy call sites; do NOT
// build new logic that depends on it. See Constants/Unity_Demotion.txt.
//
struct Sacred {
    static constexpr double V_VISC       = 0.3036887665730936;  // ln(F^3) = 3*ln(F); canonized 2026-05-22 (was 0.3000 legacy)
    // F_FERRITE: structural form = 1/2 + 1/sqrt(e) = 1.10653...
    // Day-Zero operational 1.1065 is preserved in F_OPERANS below for the
    // already-rendered entity-coordinate use case (Phi_Reflection §VI).
    static constexpr double F_FERRITE    = 1.1065;
    static constexpr double F_OPERANS    = 1.1065;  // legacy, retained
    static constexpr double PHI_GOLDEN   = 1.6180339887;
    static constexpr double H_DECAY      = 0.6065;
    static constexpr double PHI_EULER    = 0.3678;
    static constexpr double DELTA_ENT    = 0.011503;  // Δ_pura
    static constexpr double DELTA_OPERANS= 0.012000;  // Δ_operans (engine)
    static constexpr double ETA_SAT      = 0.6620;  // phi^(-6/7) (Laminar Limit); was 0.6627 (Laplace limit, deprecated near-miss)
    static constexpr double LAMBDA_LEAK  = 0.1012295888576979;  // ln(F), F=1/2+1/sqrt(e); canonized 2026-05-22 (was 0.1000 legacy)
    static constexpr double LEIDENFROST  = 1.7321;
    static constexpr double OMEGA_HUM    = 0.511503;
    [[deprecated("UNITY demoted 2026-04-08 as external-coupling artifact; do not use in new code")]]
    static constexpr double UNITY        = 0.956440;
    static constexpr double GOLDEN_ANGLE = 2.39996322972865;  // 2*pi*(1-1/phi)
};

// ── GRADUS ALCHYMIAE -- Identity color pairs ────────────────────────────
// Maps identity LAT name -> (C1 hex, C2 hex)
const QMap<QString, QPair<QColor, QColor>>& gradusAlchymiae();

// ── Identity Resolution ─────────────────────────────────────────────────
// Get the identity LAT from environment or default
QString resolveIdentityLat(const QString& fallback = "INTERPRES");

// Get colors for an identity
QPair<QColor, QColor> identityColors(const QString& identityLat);

// ── Hash Diviner (Mathematica Liber IV) ─────────────────────────────────
// SHA256(essence) -> (alpha, mu, eps) via sacred constants
struct Coordinates {
    double alpha, mu, eps;
};
Coordinates hashDiviner(const QString& essence);

}  // namespace Armistice

#endif
