/*
 * GGUF PATHS -- Implementation.
 *
 * ARMISTICE Protocol // FERRUM / MIND
 * AUTHOR: Star Seeker
 */

#include "armistice/mind/gguf_paths.h"
#include "armistice/armistice_paths.h"   // Paths::gnosisLlm()

#include <cstdlib>
#include <filesystem>
#include <string>

namespace armistice::mind {

std::string ggufRoot() {
#ifdef _MSC_VER
    char* env = nullptr;
    size_t envSize = 0;
    if (_dupenv_s(&env, &envSize, "ARMISTICE_LLM_ROOT") == 0 && env && *env) {
        std::string root(env);
        std::free(env);
        return root;
    }
    std::free(env);
#else
    if (const char* env = std::getenv("ARMISTICE_LLM_ROOT"); env && *env) {
        return env;
    }
#endif
    return Armistice::Paths::gnosisLlm().toStdString();
}

const char* ggufCatalogFilename(const std::string& shortName) {
    // Authoritative catalog. Keep filenames matching the real GGUFs in the vault.
    if (shortName == "unslop_nemo") return "UnslopNemo-12B-v4.1.i1-Q5_K_M.gguf";
    if (shortName == "magnum")      return "magnum-12b-v2-Q4_K_S.gguf";
    if (shortName == "stheno")      return "L3-8B-Stheno-v3.2-Q4_K_M-imat.gguf";
    if (shortName == "lumimaid")    return "Llama-3-Lumimaid-8B-v0.1-OAS-Q6_K-imat.gguf";
    if (shortName == "lexi")        return "Llama-3.1-8B-Lexi-Uncensored-V2-Q4_K_M.gguf";
    if (shortName == "meta_l31")    return "Meta-Llama-3.1-8B-Instruct-Q6_K.gguf";
    return nullptr;
}

std::string resolveGguf(const std::string& shortName) {
    namespace fs = std::filesystem;

    // Absolute path already? Pass through.
    fs::path maybeAbs = fs::u8path(shortName);
    if (maybeAbs.is_absolute() && fs::exists(maybeAbs)) {
        return shortName;
    }

    // Known short name -> catalog filename -> join with root.
    if (const char* filename = ggufCatalogFilename(shortName); filename) {
        fs::path full = fs::u8path(ggufRoot()) / fs::u8path(filename);
        return full.generic_u8string();
    }

    // Unknown string -- maybe a raw filename relative to the root.
    fs::path guess = fs::u8path(ggufRoot()) / fs::u8path(shortName);
    if (fs::exists(guess)) {
        return guess.generic_u8string();
    }

    // Give up and return the input. Caller will see llama_load_model fail.
    return shortName;
}

} // namespace armistice::mind
