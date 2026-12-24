// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// The Swift source counts user-visible characters. These are the few text
// questions it asks, answered from tables taken from Swift itself. Not covered:
// Indic conjuncts and prepended marks (Swift joins those into one character)
// and canonical equivalence, beyond the four punctuation marks in Same().
namespace rimes::stream::unicode {
bool Valid(std::string_view text);
std::vector<std::string_view> Characters(std::string_view text);
std::size_t Utf16Length(std::string_view text);

// These look at one entry of Characters().
bool Same(std::string_view character, std::string_view expected);
bool IsOneOf(std::string_view character, const std::vector<std::string_view>& set);
bool IsSpace(std::string_view character);
bool IsWord(std::string_view character);
bool IsNumber(std::string_view character);
bool HasWholeNumber(std::string_view character);

// CharacterSet.whitespacesAndNewlines, which works on scalars.
bool IsTrimmed(std::uint32_t scalar);
std::string_view Trim(std::string_view text);
std::string AsciiLower(std::string_view text);

// Reads the scalar at `at` and moves past it. A broken byte reads as U+FFFD.
std::uint32_t Next(std::string_view text, std::size_t& at);
} // namespace rimes::stream::unicode
