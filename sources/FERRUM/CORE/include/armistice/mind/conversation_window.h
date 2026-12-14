/*
 * ARMISTICE MIND -- deterministic recent-conversation prompt window.
 *
 * The durable transcript may be large; a model prompt may not be.  This
 * compiler keeps newest complete exchanges first, preserves both the head and
 * tail of any clipped message, and never splits a UTF-8 code point.
 */

#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace armistice::mind {

struct ConversationExchange {
    std::string user;
    std::string assistant;
    /* False means the durable transcript retained the accepted user message
     * but no model reply was committed (cancel, failure, or hard exit).  Such
     * a turn must remain available for back-references without teaching a
     * synthetic status receipt as though the assistant had said it. */
    bool answered = true;
};

namespace detail {

inline bool utf8Continuation(unsigned char value) {
    return (value & 0xC0U) == 0x80U;
}

inline size_t utf8PrefixBoundary(std::string_view value, size_t requested) {
    size_t boundary = std::min(requested, value.size());
    while (boundary > 0 && boundary < value.size()
           && utf8Continuation(static_cast<unsigned char>(value[boundary]))) {
        --boundary;
    }
    return boundary;
}

inline size_t utf8SuffixBoundary(std::string_view value, size_t requestedStart) {
    size_t boundary = std::min(requestedStart, value.size());
    while (boundary < value.size()
           && utf8Continuation(static_cast<unsigned char>(value[boundary]))) {
        ++boundary;
    }
    return boundary;
}

}  // namespace detail

inline std::string clipConversationText(std::string_view value,
                                        size_t maxBytes) {
    if (value.size() <= maxBytes) return std::string(value);
    if (maxBytes == 0) return {};

    static constexpr std::string_view marker = "\n[... omitted ...]\n";
    if (maxBytes <= marker.size() + 8) {
        const size_t prefix = detail::utf8PrefixBoundary(value, maxBytes);
        return std::string(value.substr(0, prefix));
    }

    const size_t contentBudget = maxBytes - marker.size();
    const size_t headRequest = (contentBudget * 45U) / 100U;
    const size_t tailRequest = contentBudget - headRequest;
    const size_t head = detail::utf8PrefixBoundary(value, headRequest);
    const size_t tailStart = detail::utf8SuffixBoundary(
        value, value.size() - std::min(tailRequest, value.size()));

    std::string clipped;
    clipped.reserve(maxBytes);
    clipped.append(value.data(), head);
    clipped.append(marker.data(), marker.size());
    clipped.append(value.data() + tailStart, value.size() - tailStart);
    if (clipped.size() > maxBytes) {
        const size_t safe = detail::utf8PrefixBoundary(clipped, maxBytes);
        clipped.resize(safe);
    }
    return clipped;
}

/*
 * Build one canonical prompt block.  `exchanges` must be chronological.
 * Newest exchanges receive the largest share; older exchanges are included
 * only while the byte ceiling permits.  The returned block is either empty or
 * no larger than `maxBytes`.
 */
inline std::string buildConversationWindow(
    const std::vector<ConversationExchange>& exchanges,
    size_t maxBytes,
    size_t maxExchanges = 6) {
    static constexpr std::string_view header =
        "RECENT CONVERSATION (most recent last):\n";
    static constexpr std::string_view userPrefix = "USER: ";
    static constexpr std::string_view assistantPrefix = "ASSISTANT: ";
    static constexpr std::string_view unansweredPrefix =
        "UNANSWERED USER MESSAGE: ";
    static constexpr std::string_view separator = "\n";
    static constexpr std::string_view footer = "---\n\n";

    if (exchanges.empty() || maxExchanges == 0
        || maxBytes <= header.size() + footer.size()
                       + unansweredPrefix.size() + separator.size()) {
        return {};
    }

    const size_t first = exchanges.size() > maxExchanges
        ? exchanges.size() - maxExchanges : 0;
    struct RenderedExchange {
        std::string user;
        std::string assistant;
        bool answered = true;
    };
    std::vector<RenderedExchange> selectedNewestFirst;
    selectedNewestFirst.reserve(exchanges.size() - first);

    size_t remaining = maxBytes - header.size() - footer.size();
    const size_t answeredFixedBytes =
        userPrefix.size() + assistantPrefix.size() + separator.size() * 2U;
    const size_t unansweredFixedBytes =
        unansweredPrefix.size() + separator.size();
    constexpr size_t minMessageBytes = 48;

    for (size_t cursor = exchanges.size(); cursor > first; --cursor) {
        const ConversationExchange& source = exchanges[cursor - 1];
        if (source.user.empty() && source.assistant.empty()) continue;
        const bool answered = source.answered && !source.assistant.empty();
        if (!answered && source.user.empty()) continue;
        const size_t fixedBytes =
            answered ? answeredFixedBytes : unansweredFixedBytes;
        if (remaining <= fixedBytes) break;
        const size_t contentRoom = remaining - fixedBytes;
        if (answered && contentRoom < minMessageBytes * 2U) break;

        const bool newest = selectedNewestFirst.empty();
        const size_t preferredCap = std::max<size_t>(
            minMessageBytes,
            newest ? (maxBytes * 35U) / 100U : maxBytes / 6U);
        size_t userCap = preferredCap;
        if (!answered) {
            /* With no assistant reply competing for the exchange budget, give
             * the accepted user message both sides' allowance.  If it is the
             * only eligible exchange, use every available byte. */
            const bool onlyEligibleExchange =
                newest && cursor - 1 == first;
            userCap = onlyEligibleExchange
                ? contentRoom
                : std::min(contentRoom, preferredCap * 2U);
        }
        size_t userBudget = std::min(userCap, source.user.size());
        size_t assistantBudget = answered
            ? std::min(preferredCap, source.assistant.size()) : 0U;

        if (answered && userBudget + assistantBudget > contentRoom) {
            const size_t minimumTotal = minMessageBytes * 2U;
            if (contentRoom < minimumTotal) break;

            userBudget = std::max(
                minMessageBytes,
                std::min(userBudget, contentRoom / 2U));
            assistantBudget = contentRoom - userBudget;
            if (assistantBudget < minMessageBytes) {
                assistantBudget = minMessageBytes;
                userBudget = contentRoom - assistantBudget;
            }
        } else if (!answered) {
            userBudget = std::min(userBudget, contentRoom);
        }

        RenderedExchange rendered;
        rendered.answered = answered;
        rendered.user = clipConversationText(source.user, userBudget);
        if (answered) {
            rendered.assistant =
                clipConversationText(source.assistant, assistantBudget);
        }
        const size_t used = fixedBytes + rendered.user.size()
                          + rendered.assistant.size();
        if (used > remaining) break;
        remaining -= used;
        selectedNewestFirst.push_back(std::move(rendered));
    }

    if (selectedNewestFirst.empty()) return {};

    std::string block;
    block.reserve(maxBytes - remaining);
    block.append(header.data(), header.size());
    for (auto it = selectedNewestFirst.rbegin();
         it != selectedNewestFirst.rend(); ++it) {
        const std::string_view renderedUserPrefix =
            it->answered ? userPrefix : unansweredPrefix;
        block.append(
            renderedUserPrefix.data(), renderedUserPrefix.size());
        block += it->user;
        block.append(separator.data(), separator.size());
        if (it->answered) {
            block.append(
                assistantPrefix.data(), assistantPrefix.size());
            block += it->assistant;
            block.append(separator.data(), separator.size());
        }
    }
    block.append(footer.data(), footer.size());
    if (block.size() > maxBytes) {
        const size_t safe = detail::utf8PrefixBoundary(block, maxBytes);
        block.resize(safe);
    }
    return block;
}

}  // namespace armistice::mind
