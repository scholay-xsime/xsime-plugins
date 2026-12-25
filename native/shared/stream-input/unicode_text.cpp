// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
#include "unicode_text.hpp"
#include "unicode_tables.hpp"
#include <algorithm>
#include <iterator>

namespace rimes::stream::unicode {
namespace {
constexpr std::uint32_t kBroken = 0xFFFD, kJoiner = 0x200D;

template <std::size_t Size> bool In(const Range (&table)[Size], std::uint32_t scalar) {
    const auto found = std::upper_bound(std::begin(table), std::end(table), scalar,
                                        [](std::uint32_t value, const Range& range) { return value < range.first; });
    return found != std::begin(table) && scalar <= std::prev(found)->last;
}
bool Between(std::uint32_t value, std::uint32_t first, std::uint32_t last) { return value >= first && value <= last; }
bool IsControl(std::uint32_t s) {
    return s < 0x20 || Between(s, 0x7F, 0x9F) || s == 0xAD || s == 0x61C || s == 0x180E || s == 0x200B ||
           s == 0x200E || s == 0x200F || Between(s, 0x2028, 0x202E) || Between(s, 0x2060, 0x206F) || s == 0xFEFF ||
           Between(s, 0xFFF0, 0xFFFB) || Between(s, 0x13430, 0x1343F) || Between(s, 0x1BCA0, 0x1BCA3) ||
           Between(s, 0x1D173, 0x1D17A) || Between(s, 0xE0000, 0xE001F);
}
enum class Hangul { None, L, V, T, LV, LVT };
Hangul HangulKind(std::uint32_t s) {
    if (Between(s, 0x1100, 0x115F) || Between(s, 0xA960, 0xA97C)) return Hangul::L;
    if (Between(s, 0x1160, 0x11A7) || Between(s, 0xD7B0, 0xD7C6)) return Hangul::V;
    if (Between(s, 0x11A8, 0x11FF) || Between(s, 0xD7CB, 0xD7FB)) return Hangul::T;
    if (Between(s, 0xAC00, 0xD7A3)) return (s - 0xAC00) % 28 == 0 ? Hangul::LV : Hangul::LVT;
    return Hangul::None;
}
bool HangulJoins(Hangul before, Hangul after) {
    if (before == Hangul::L) return after != Hangul::None && after != Hangul::T;
    if (before == Hangul::V || before == Hangul::LV) return after == Hangul::V || after == Hangul::T;
    return (before == Hangul::T || before == Hangul::LVT) && after == Hangul::T;
}
std::uint32_t First(std::string_view character) {
    std::size_t at = 0;
    return character.empty() ? 0 : Next(character, at);
}
} // namespace

std::uint32_t Next(std::string_view text, std::size_t& at) {
    const auto byte = [&](std::size_t index) { return static_cast<std::uint32_t>(static_cast<unsigned char>(text[index])); };
    const auto lead = byte(at);
    const std::size_t length = lead < 0x80 ? 1 : lead >= 0xC2 && lead < 0xE0 ? 2 : lead >= 0xE0 && lead < 0xF0 ? 3
                             : lead >= 0xF0 && lead < 0xF5 ? 4 : 0;
    if (length == 0 || length > text.size() - at) { ++at; return kBroken; }
    auto value = length == 1 ? lead : lead & (0x7FU >> length);
    for (std::size_t index = 1; index < length; ++index) {
        const auto next = byte(at + index);
        if ((next & 0xC0U) != 0x80U) { ++at; return kBroken; }
        value = (value << 6) | (next & 0x3FU);
    }
    if ((length == 3 && value < 0x800) || (length == 4 && value < 0x10000) || value > 0x10FFFF ||
        Between(value, 0xD800, 0xDFFF)) { ++at; return kBroken; }
    at += length;
    return value;
}
bool Valid(std::string_view text) {
    for (std::size_t at = 0; at < text.size();) {
        const auto start = at;
        if (Next(text, at) == kBroken && at - start == 1) return false;
    }
    return true;
}
std::vector<std::string_view> Characters(std::string_view text) {
    std::vector<std::string_view> result;
    result.reserve(text.size());
    std::size_t start = 0, flags = 0;
    std::uint32_t previous = 0;
    bool pictograph = false; // the character so far is a pictograph and its marks
    for (std::size_t at = 0; at < text.size();) {
        const auto position = at;
        const auto scalar = Next(text, at);
        const bool flag = Between(scalar, 0x1F1E6, 0x1F1FF);
        bool joins = false;
        if (position != 0) {
            if (previous == '\r' && scalar == '\n') joins = true;
            else if (!IsControl(previous) && !IsControl(scalar))
                joins = In(kJoins, scalar) || (previous == kJoiner && pictograph && In(kPictographs, scalar)) ||
                        (flag && flags % 2 == 1) || HangulJoins(HangulKind(previous), HangulKind(scalar));
            if (!joins) { result.push_back(text.substr(start, position - start)); start = position; }
        }
        if (In(kPictographs, scalar)) pictograph = true;
        else if (!joins) pictograph = false;
        flags = flag ? flags + 1 : 0;
        previous = scalar;
    }
    if (start < text.size()) result.push_back(text.substr(start));
    return result;
}
std::size_t Utf16Length(std::string_view text) {
    std::size_t length = 0;
    for (std::size_t at = 0; at < text.size();) length += Next(text, at) > 0xFFFF ? 2U : 1U;
    return length;
}
bool Same(std::string_view character, std::string_view expected) {
    if (character == "\xCD\xBE") character = ";";             // U+037E
    else if (character == "\xE1\xBF\xAF") character = "`";    // U+1FEF
    else if (character == "\xE2\x8C\xA9") character = "〈";   // U+2329
    else if (character == "\xE2\x8C\xAA") character = "〉";   // U+232A
    return character == expected;
}
bool IsOneOf(std::string_view character, const std::vector<std::string_view>& set) {
    return std::any_of(set.begin(), set.end(), [&](std::string_view item) { return Same(character, item); });
}
bool IsSpace(std::string_view character) {
    const auto s = First(character);
    return s != 0x200B && IsTrimmed(s);
}
bool IsWord(std::string_view character) { return In(kWords, First(character)); }
bool IsNumber(std::string_view character) { return In(kNumbers, First(character)); }
bool HasWholeNumber(std::string_view character) {
    std::size_t at = 0;
    return !character.empty() && In(kWholeNumbers, Next(character, at)) && at == character.size();
}
bool IsTrimmed(std::uint32_t s) {
    return Between(s, 0x9, 0xD) || s == 0x20 || s == 0x85 || s == 0xA0 || s == 0x1680 || Between(s, 0x2000, 0x200B) ||
           s == 0x2028 || s == 0x2029 || s == 0x202F || s == 0x205F || s == 0x3000;
}
std::string_view Trim(std::string_view text) {
    std::size_t first = text.size(), last = 0;
    for (std::size_t at = 0; at < text.size();) {
        const auto start = at;
        if (IsTrimmed(Next(text, at))) continue;
        first = std::min(first, start);
        last = at;
    }
    return first < last ? text.substr(first, last - first) : std::string_view();
}
std::string AsciiLower(std::string_view text) {
    std::string result(text);
    for (auto& c : result) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return result;
}
} // namespace rimes::stream::unicode
