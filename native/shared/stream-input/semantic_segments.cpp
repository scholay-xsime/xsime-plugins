// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
#include "stream_core.hpp"
#include "unicode_text.hpp"
#include <algorithm>

// SemanticBlockSegmenter.swift for one block: exact text, cut after sentences
// and clauses, four Latin words or 48 characters; code, quotations and
// addresses stay whole up to 160 characters; at most 200 pieces.
namespace rimes::stream {
namespace {
using Set = std::vector<std::string_view>;
constexpr std::size_t kLatinWords = 4, kPreferred = 48, kProtected = 160;
const Set kBoundaries{"。", "！", "？", "!", "?", "；", ";", "，", ",", "：", ":", "."};
const Set kClosings{"”", "’", "\"", "'", "）", ")", "】", "]", "》", "〉", "」", "』"};
const Set kAddressEnds{"。", "！", "？", "；", "，", "：", "”", "’", "\"", "'", "）", "】", "》", "〉", "」", "』"};
const Set kOpeners{"“", "‘", "「", "『", "《", "〈", "\"", "'"};
const Set kClosers{"”", "’", "」", "』", "》", "〉", "\"", "'"};

bool EndsWith(std::string_view text, std::string_view end) {
    return text.size() >= end.size() && text.substr(text.size() - end.size()) == end;
}
bool Latin(std::string_view c) {
    return c.size() == 1 && ((c[0] >= '0' && c[0] <= '9') || (c[0] >= 'A' && c[0] <= 'Z') || (c[0] >= 'a' && c[0] <= 'z'));
}
bool Boundary(std::string_view c, std::string_view previous, std::string_view next, std::string_view token) {
    using unicode::Same;
    if (!unicode::IsOneOf(c, kBoundaries)) return false;
    if ((Same(c, ",") || Same(c, ".") || Same(c, "，") || Same(c, "：") || Same(c, ":")) &&
        unicode::HasWholeNumber(previous) && unicode::HasWholeNumber(next)) return false;
    if (Same(c, ".")) {
        // Domains, versions and abbreviations are not the end of a sentence.
        if (!next.empty() && !unicode::IsSpace(next) && !unicode::IsOneOf(next, kClosings)) return false;
        static const Set abbreviations{"dr", "mr", "mrs", "ms", "prof", "sr", "jr", "st", "vs"};
        const auto word = token.size() <= 4 ? unicode::AsciiLower(token) : std::string();
        if (!word.empty() && std::find(abbreviations.begin(), abbreviations.end(), word) != abbreviations.end()) return false;
        const auto characters = unicode::Characters(token);
        if (std::all_of(characters.begin(), characters.end(), unicode::IsNumber)) return false;
    }
    if (Same(c, ":") && next == "/") {
        const auto scheme = unicode::AsciiLower(token.substr(token.size() - std::min<std::size_t>(token.size(), 5)));
        if (EndsWith(scheme, "http") || EndsWith(scheme, "https")) return false;
    }
    return true;
}
} // namespace

std::vector<std::string> SemanticSegments(std::string_view text) {
    using namespace unicode;
    std::vector<std::string> result;
    if (Trim(text).empty()) return result;
    std::string current, token;
    std::vector<std::string_view> quotes;
    std::size_t count = 0, words = 0, code = 0;
    bool in_word = false, pending = false, address = false;
    const auto flush = [&] {
        if (current.empty()) return;
        if (Trim(current).empty()) {
            if (result.empty()) return; // leading white space stays with the first piece
            result.back() += current;
        } else result.push_back(current);
        current.clear();
        token.clear();
        count = words = 0;
        in_word = pending = address = false;
    };
    const auto characters = Characters(text);
    for (std::size_t at = 0; at < characters.size(); ++at) {
        const auto c = characters[at];
        const auto previous = at > 0 ? characters[at - 1] : std::string_view();
        const auto next = at + 1 < characters.size() ? characters[at + 1] : std::string_view();
        if (Same(c, "`")) {
            std::size_t run = 1;
            while (at + run < characters.size() && Same(characters[at + run], "`")) ++run;
            if ((pending || count >= kPreferred) && code == 0 && quotes.empty() && !address) flush();
            for (std::size_t index = 0; index < run; ++index) current += characters[at + index];
            count += run;
            token.clear();
            address = in_word = false;
            code = code == 0 ? run : code == run ? 0 : code;
            at += run - 1;
            continue;
        }
        const bool space = IsSpace(c), ends_address = address && (space || IsOneOf(c, kAddressEnds));
        if (ends_address) { address = false; token.clear(); }
        const bool is_protected = code != 0 || !quotes.empty() || address;
        const bool closing = IsOneOf(c, kClosings);
        if (pending && !space && !closing && !is_protected) flush();
        const bool continues = Latin(c) || ((Same(c, "'") || Same(c, "’") || Same(c, "-")) && Latin(previous) && Latin(next));
        if (count >= (is_protected ? kProtected : kPreferred) && !closing && !IsOneOf(c, kBoundaries) && !ends_address &&
            (count >= kProtected || (!address && !(in_word && continues)))) flush();
        if (Latin(c) && !in_word) ++words;
        in_word = continues;
        current += c;
        ++count;
        std::string_view before = token;
        if (space) {
            token.clear();
            address = in_word = false;
            before = {};
        } else {
            token += c;
            before = std::string_view(token).substr(0, token.size() - c.size());
            const auto end = AsciiLower(std::string_view(token).substr(token.size() - std::min<std::size_t>(token.size(), 8)));
            if (EndsWith(end, "https://") || EndsWith(end, "http://") || EndsWith(end, "www.")) address = true;
        }
        if (code == 0 && !address) {
            const auto opener = std::find_if(kOpeners.begin(), kOpeners.end(), [&](std::string_view o) { return Same(c, o); });
            const bool apostrophe = (Same(c, "'") || Same(c, "’")) && !previous.empty() && IsWord(previous);
            if (!quotes.empty() && Same(c, quotes.back())) quotes.pop_back();
            else if (opener != kOpeners.end() && !apostrophe) quotes.push_back(kClosers[static_cast<std::size_t>(opener - kOpeners.begin())]);
        }
        if (c == "\n") flush();
        else if (!is_protected && Boundary(c, previous, next, before)) pending = true;
        else if (pending && space) flush();
        else if (space && words >= kLatinWords && code == 0 && quotes.empty() && !address) flush();
    }
    flush();
    if (result.size() <= kMaximumSegments) return result;
    std::vector<std::string> groups;
    for (std::size_t at = 0; at < result.size();) {
        const auto left = kMaximumSegments - groups.size();
        const auto end = at + (result.size() - at + left - 1) / left;
        std::string group;
        for (; at < end; ++at) group += result[at];
        groups.push_back(std::move(group));
    }
    return groups;
}
} // namespace rimes::stream
