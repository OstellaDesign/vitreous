/*
 * GGUF PATHS -- Canonical resolution of GGUF model files.
 *
 * GGUFs live in CODEX/ARTIFACTS/_SYSTEM/.GNOSIS/.LLM/. They are content,
 * not code, and do not move. This header provides static helpers to
 * resolve them by short name (e.g. "unslop_nemo" -> full path).
 *
 * ARMISTICE Protocol // FERRUM / MIND
 * AUTHOR: Star Seeker
 */

#pragma once

#include <string>

namespace armistice::mind {

/**
 * Canonical root of the GGUF vault.
 * Resolves to C:\ARMISTICE\CODEX\ARTIFACTS\_SYSTEM\.GNOSIS\.LLM by default.
 * Override via ARMISTICE_LLM_ROOT env var.
 */
std::string ggufRoot();

/**
 * Resolve a short model name to an absolute GGUF path.
 * Short names are arbitrary convenience keys; see ggufCatalog() for defaults.
 * If the short name is unknown, returns the input unchanged (caller may have
 * already passed an absolute path).
 */
std::string resolveGguf(const std::string& shortName);

/**
 * Default model short-name catalog.
 * Keys:
 *   "unslop_nemo"  -- UnslopNemo 12B Q5_K_M (primary narrator/daemon)
 *   "magnum"       -- magnum-12b-v2 Q4_K_S (creative prose backup)
 *   "stheno"       -- L3-8B-Stheno Q4_K_M (lighter CPU fallback)
 *   "lumimaid"     -- Llama-3-Lumimaid-8B Q6_K
 *   "lexi"         -- Llama-3.1-8B-Lexi-Uncensored Q4_K_M
 *   "meta_l31"     -- Meta-Llama-3.1-8B-Instruct Q6_K
 */
const char* ggufCatalogFilename(const std::string& shortName);

} // namespace armistice::mind
