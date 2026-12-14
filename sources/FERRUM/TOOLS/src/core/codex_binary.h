/*
 * CODEX BINARY -- Pre-compiled binary codex format.
 * Parse Translexicon once, save as binary, load in microseconds
 * via memory mapping (Windows CreateFileMapping + MapViewOfFile).
 *
 * Binary format: [MAGIC "ARMX"] [version u32] [count u32] [reserved u32] [Entity[count]]
 * Each Entity: [name 256 bytes] [tag 64 bytes] [alpha f64] [mu f64] [eps f64] [zoom f64]
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Architectus
 */

#ifndef CODEX_BINARY_H
#define CODEX_BINARY_H

#include <stdint.h>
#include "forge_common.h"

#ifdef _WIN32
  #define EXPORT __declspec(dllexport)
#else
  #define EXPORT __attribute__((visibility("default")))
#endif

/* =========================================================================
 * BINARY FORMAT CONSTANTS
 * ========================================================================= */

#define CODEX_MAGIC   0x584D5241  /* "ARMX" little-endian */
#define CODEX_VERSION 1

/* =========================================================================
 * BINARY HEADER
 * ========================================================================= */

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t count;
    uint32_t reserved;
} CodexHeader;

/* =========================================================================
 * BINARY ENTITY (fixed-size, directly memory-mappable)
 * Must match Entity layout in forge_common.h for cast compatibility.
 * ========================================================================= */

typedef struct {
    char     name[256];
    char     tag[64];
    double   alpha;
    double   mu;
    double   eps;
    double   zoom;
} BinaryEntity;

/* =========================================================================
 * API
 * ========================================================================= */

/*
 * Compile a text Translexicon codex to binary format.
 * Parses the .txt, writes a flat binary with CodexHeader + BinaryEntity[].
 * Returns 0 on success, -1 on failure.
 */
EXPORT int codex_compile(const char *txt_path, const char *bin_path);

/*
 * Load binary codex via memory mapping.
 * Returns a Codex* whose entities point directly into the mapped region --
 * zero-copy, zero-parse. The Codex.entities array is backed by the mmap.
 * Free with codex_unmap() (NOT codex_free()).
 */
EXPORT Codex *codex_load_binary(const char *bin_path);

/*
 * Unmap and free a binary-loaded codex.
 * Closes the file mapping handles and frees the Codex wrapper.
 */
EXPORT void codex_unmap(Codex *codex);

/*
 * Smart loader: auto-detects the fastest path.
 *   - If .bin exists and is newer than .txt => load binary
 *   - Otherwise parse .txt, compile to .bin, then load binary
 * Returns NULL on failure.
 */
EXPORT Codex *codex_load_smart(const char *txt_path);

#endif /* CODEX_BINARY_H */
