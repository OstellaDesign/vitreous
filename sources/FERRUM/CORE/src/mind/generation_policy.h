// Production-used, backend-free streaming and token-budget boundaries.
#pragma once

#include "armistice/mind/reranker_mind.h"
#include <algorithm>
#include <cstddef>
#include <utility>

namespace armistice::mind::detail {

// Input is model UTF-8; only the final incomplete codepoint is retained.
inline size_t completeUtf8Prefix(std::string_view text) {
    if (text.empty()) return 0;
    size_t lead = text.size() - 1;
    while (lead > 0 && (static_cast<unsigned char>(text[lead]) & 0xc0) == 0x80)
        --lead;
    const auto byte = static_cast<unsigned char>(text[lead]);
    const size_t need = byte < 0x80 ? 1 : byte >= 0xf0 ? 4
        : byte >= 0xe0 ? 3 : byte >= 0xc0 ? 2 : 1;
    return text.size() - lead >= need ? text.size() : lead;
}

class StreamingTextBuffer {
public:
    explicit StreamingTextBuffer(const std::vector<std::string>& stops)
        : m_stops(stops) {}

    std::string push(std::string_view piece) {
        if (m_stopped || m_finished) return {};
        m_pending.append(piece.data(), piece.size());
        size_t match = std::string::npos;
        for (const auto& stop : m_stops) {
            if (!stop.empty()) match = std::min(match, m_pending.find(stop));
        }
        if (match != std::string::npos) {
            m_stopped = true;
            // Matching is byte-exact. Valid UTF-8 markers start at character
            // boundaries; never publish an incomplete codepoint before one.
            std::string out = m_pending.substr(0,
                completeUtf8Prefix(std::string_view(m_pending).substr(0, match)));
            m_pending.clear();
            return out;
        }

        // Only an ambiguous suffix is held, not the growing transcript.
        size_t held = 0;
        for (const auto& stop : m_stops) {
            if (stop.empty()) continue;
            const size_t limit = std::min(m_pending.size(), stop.size() - 1);
            for (size_t size = limit; size > held; --size) {
                if (m_pending.compare(m_pending.size() - size, size,
                                      stop, 0, size) == 0) {
                    held = size;
                    break;
                }
            }
        }
        const size_t cut = completeUtf8Prefix(
            std::string_view(m_pending).substr(0, m_pending.size() - held));
        std::string out = m_pending.substr(0, cut);
        m_pending.erase(0, cut);
        return out;
    }

    // On normal EOF/limit, a merely partial stop marker is ordinary text.
    // Preserve the prior final-byte fallback if a backend ends mid-codepoint.
    std::string finish() {
        if (m_finished) return {};
        m_finished = true;
        return std::exchange(m_pending, {});
    }

    bool stopped() const { return m_stopped; }
    size_t pendingBytes() const { return m_pending.size(); }

private:
    std::vector<std::string> m_stops;
    std::string m_pending;
    bool m_stopped = false;
    bool m_finished = false;
};

enum class PromptDecodeResult { Complete, Cancelled, Failed };

// A single synchronous decode remains backend-owned until it returns. These
// boundaries prevent every remaining prompt batch from running after Stop.
template<class Cancelled, class Decode>
PromptDecodeResult decodePromptBatches(size_t tokenCount, size_t batchSize,
                                      Cancelled cancelled, Decode decode) {
    if (cancelled()) return PromptDecodeResult::Cancelled;
    if (batchSize == 0) return PromptDecodeResult::Failed;
    for (size_t cursor = 0; cursor < tokenCount;) {
        if (cancelled()) return PromptDecodeResult::Cancelled;
        const size_t count = std::min(tokenCount - cursor, batchSize);
        const bool ok = decode(cursor, count);
        if (cancelled()) return PromptDecodeResult::Cancelled;
        if (!ok) return PromptDecodeResult::Failed;
        cursor += count;
    }
    return PromptDecodeResult::Complete;
}

inline std::vector<int32_t> buildRerankerPair(
    const std::vector<int32_t>& query, const std::vector<int32_t>& passage,
    size_t maxTokens, int32_t bos, int32_t eos, int32_t separator) {
    const int32_t middle = separator >= 0 ? separator : eos;
    const size_t specials = (bos >= 0 ? 1U : 0U) + (eos >= 0 ? 2U : 0U)
        + (middle >= 0 ? 1U : 0U);
    if (query.empty() || passage.empty() || maxTokens < specials + 2) return {};
    const size_t payload = maxTokens - specials;
    // Half is available to each side. Unused passage space can go to a long
    // query; unused query space always goes to the passage. Short queries and
    // every pair already fitting the old ceiling are unchanged.
    const size_t queryLimit = std::max(payload / 2,
        payload - std::min(payload - 1, passage.size()));
    const size_t queryCount = std::min(query.size(), queryLimit);
    const size_t passageCount = std::min(passage.size(), payload - queryCount);
    std::vector<int32_t> out;
    out.reserve(specials + queryCount + passageCount);
    if (bos >= 0) out.push_back(bos);
    if (queryCount == query.size()) {
        out.insert(out.end(), query.begin(), query.end());
    } else {
        // Preserve both the setup and the current question at the tail.
        const size_t head = queryCount / 2;
        out.insert(out.end(), query.begin(), query.begin() + head);
        out.insert(out.end(), query.end() - (queryCount - head), query.end());
    }
    if (eos >= 0) out.push_back(eos);
    if (middle >= 0) out.push_back(middle);
    out.insert(out.end(), passage.begin(), passage.begin() + passageCount);
    if (eos >= 0) out.push_back(eos);
    return out;
}

template<class Cancelled, class Tokenize, class Score>
RerankBatchResult scoreRerankerPairs(
    std::string_view query, const std::vector<std::string>& passages,
    Cancelled cancelled, Tokenize tokenize, Score score) {
    RerankBatchResult result;
    auto cancelResult = [&]() {
        result.cancelled = true;
        result.scores.clear();
        return result;
    };
    if (cancelled()) return cancelResult();
    if (passages.empty()) return result;
    const auto queryTokens = tokenize(query);
    if (cancelled()) return cancelResult();
    result.scores.reserve(passages.size());
    for (const auto& passage : passages) {
        if (cancelled()) return cancelResult();
        const float value = score(queryTokens, passage);
        if (cancelled()) return cancelResult();
        result.scores.push_back(value);
    }
    return result;
}

} // namespace armistice::mind::detail
