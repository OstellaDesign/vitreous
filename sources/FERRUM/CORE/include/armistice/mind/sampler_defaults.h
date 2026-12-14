/*
 * sampler_defaults.h -- Shared sampler defaults for the fleet.
 *
 * One source of truth so Oracle's Speaker and Simulacra's chat don't
 * drift apart. Two presets:
 *
 *   chatDefault()   -- general assistant prose. Lower temp, conservative
 *                      penalties, DRY enabled. Used by Oracle Speaker
 *                      and any other "answer the question" call site.
 *   personaDefault()-- soul personas / roleplay voice. Higher temp,
 *                      OpenAI-style presence+frequency penalties (0.6
 *                      each, ported from Python Simulacra), DRY off so
 *                      character cadence isn't broken. Used by Simulacra.
 *
 * Both apps call these in their worker before each generate() so a
 * tweak here propagates fleet-wide on next build.
 *
 * ARMISTICE Protocol // shared sampler doctrine
 */

#pragma once

#include "armistice/mind/mind.h"

namespace armistice::mind {

inline SamplingParams chatDefault() {
    SamplingParams p;
    p.temp             = 0.70f;
    p.topP             = 0.90f;
    p.topK             = 40;
    p.minP             = 0.05f;
    p.repeatPen        = 1.10f;
    p.repeatLast       = 64;
    p.presencePenalty  = 0.30f;   // mild — Oracle wants topic drift to keep new turns from echoing
    p.frequencyPenalty = 0.30f;
    p.dryMultiplier    = 0.80f;   // verbatim-loop killer
    p.dryBase          = 1.75f;
    p.dryAllowedLen    = 2;
    p.maxTokens        = 768;
    return p;
}

inline SamplingParams personaDefault() {
    SamplingParams p;
    p.temp             = 0.85f;   // warmer for personality
    p.topP             = 0.92f;
    p.topK             = 40;
    p.minP             = 0.05f;
    p.repeatPen        = 1.10f;
    p.repeatLast       = 64;
    p.presencePenalty  = 0.60f;   // Python Simulacra value
    p.frequencyPenalty = 0.60f;   // Python Simulacra value
    /* DRY OFF for persona work -- a soul's voice often legitimately
     * repeats stock phrases ("Grab a chair, nephew"), and DRY would
     * sand that off. RepetitionGuard at the worker level still catches
     * runaway loops without flattening the persona. */
    p.dryMultiplier    = 0.0f;
    p.maxTokens        = 768;
    return p;
}

}  // namespace armistice::mind
