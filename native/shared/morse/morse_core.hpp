// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
//
// Morse plug-in: Space is the key, a pause ends the letter, a longer pause the word. Port of
// native/macos/Morse{Code,Workspace,Sidetone}.swift and the geometry of MorseInputBarView.swift.
// The caller supplies: key events with their time (seconds on one monotonic clock), a timer for
// Workspace::NextDeadline(), the audio device that calls Sidetone::Render, storage for the speed
// (Timing::id), and delivery of the finished words.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace rimes::morse {
inline constexpr char kPluginID[] = "builtin.morse";
enum class Symbol { Dot, Dash };
using Symbols = std::vector<Symbol>;

// International Morse (ITU-R M.1677-1). 0 when the symbols form no character.
char CharacterFor(const Symbols& symbols);
bool IsErrorSign(const Symbols& symbols);     // eight or more dots: erase one character
bool HasContinuation(const Symbols& symbols); // more symbols could still form a character
struct Code { const char* symbols; char character; }; // ".-"
const std::vector<Code>& Alphabet();

struct Timing {
    const char* id;
    const char* title;
    double dash_threshold, letter_gap, word_gap; // seconds
};
const std::vector<Timing>& Timings();            // slow, standard, fast
const Timing& TimingFor(std::string_view id);    // unknown -> standard
std::string TimingToolTip(const Timing& timing);

class Keyer {
public:
    enum class EventKind { Letter, Erase, WordBreak };
    struct Event {
        EventKind kind;
        char character = 0; // Letter: 0 means the symbols form no character
        Symbols symbols;
    };
    explicit Keyer(const Timing& timing) : timing_(timing) {}
    bool Press(double time);                    // false when already held (key repeat)
    std::optional<Symbol> Release(double time);
    std::vector<Event> Advance(double time);    // boundaries the silence up to `time` has reached
    std::vector<Event> Flush();                 // commit what is pending now
    bool DropLastSymbol();
    void Reset();
    void SetTiming(const Timing& timing) { timing_ = timing; }
    const Timing& CurrentTiming() const { return timing_; }
    const Symbols& Pending() const { return pending_; }
    std::optional<double> PressStartedAt() const { return press_started_at_; }
    bool Pressed() const { return press_started_at_.has_value(); }
    std::optional<double> NextDeadline() const;
private:
    Event CommitLetter();
    Timing timing_;
    Symbols pending_;
    std::optional<double> press_started_at_, last_release_at_;
    bool word_open_ = false;
};

inline constexpr double kSweepPeriod = 4, kRejectedSeconds = 1.2, kFrameSeconds = 1.0 / 30;
struct Mark {
    double start;
    std::optional<double> end;    // none: still held
    std::optional<Symbol> symbol;
};
struct TapeSnapshot {
    double now = 0;
    std::vector<Mark> marks;
    std::vector<double> letter_ticks;
    Symbols pending;
    char candidate = 0;
    bool dead_end = false, pressed = false, press_is_dash = false, last_rejected = false;
};

// What the input bar shows. Sizes are in points at 100 %.
namespace bar {
inline constexpr double kSlotHeight = 18, kMappingWidth = 24, kCombineMinimumWidth = 64, kCombinePadding = 14,
                        kDotAdvance = 9, kDashAdvance = 17, kSlotGap = 5, kTapeGap = 10, kLightSize = 8, kLightGap = 8,
                        kLightInset = 12, kMinimumTapeWidth = 20, kDotSize = 5, kDashWidth = 13, kDashHeight = 4, kSymbolGap = 4,
                        kMarkHeight = 6, kMinimumMarkWidth = 2, kCursorWidth = 1.5, kWipedPart = 0.04;
inline constexpr char kCombineEmpty[] = "待组合";
double CombineWidth(const Symbols& pending);
std::string MappingText(const TapeSnapshot& snapshot);       // "A", "?" (dead end), "✕" (rejected) or "·"
std::string AccessibilityText(const TapeSnapshot& snapshot); // of the element named 摩斯电码输入
struct Segment { double left, right; bool dash; };            // parts of the tape width, 0…1
struct Tape {
    std::vector<Segment> marks;
    std::vector<double> ticks;
    double cursor = 0;
};
Tape TapePicture(const TapeSnapshot& snapshot);               // left to right, wraps every kSweepPeriod
}

enum class Sound { KeyDown, KeyUp, Letter, Reject, Shutdown };
struct Word {
    std::uint64_t id = 0;
    std::string text;          // with its leading space
    bool closed = false;       // finished: can be delivered
};
class Workspace {
public:
    enum class Key { Space, Backspace, Other };
    explicit Workspace(std::string_view timing_id = "standard", std::function<void(Sound)> sound = {});

    // Selected = Morse is the chosen plug-in and running. Deselecting releases a held key.
    void SetSelected(bool selected, double time);
    void SetProtected(bool on);  // discards everything keyed
    void Pause(double time);     // Buffer closes: finished words stay
    void Reset();                // refresh button, plug-in stopped
    bool Active() const { return selected_ && !protected_; }

    // Returns true when the key belongs to Morse. `code` is any stable physical key number;
    // `shortcut` is Ctrl, Alt or the system key; `character` is what the key would type, 0 for none.
    bool KeyDown(Key key, std::uint32_t code, bool repeat, bool shortcut, char32_t character, double time);
    // A key taken on key-down is Morse's on key-up too, wherever the focus is by then.
    bool KeyUp(std::uint32_t code, double time);
    void Press(double time);     // the same as Space, for a button
    void Release(double time);

    // Call Advance at this time (wait at least kMinimumWait). It does nothing before that.
    std::optional<double> NextDeadline() const { return deadline_; }
    static constexpr double kMinimumWait = 0.005;
    void Advance(double time);
    bool EraseOne();             // the last pending symbol, else the last character

    bool SetTiming(std::string_view id);
    const Timing& CurrentTiming() const { return keyer_.CurrentTiming(); }

    TapeSnapshot Tape(double now) const;
    bool Animating(double now) const;
    const std::vector<Word>& Words() const { return words_; } // hide them while protected
    std::string OutputText() const;
    std::string Status() const;

    // Delivery. PrepareDelivery is Return: commits the pending letter and the open word.
    bool PrepareDelivery(double time);
    std::vector<Word> Deliverable() const;
    bool Incomplete() const;
    std::uint64_t Generation() const { return generation_; }
    // Removes delivered words. False when the generation is old or nothing matched.
    // `drained` is set when nothing is left at all.
    bool Consume(const std::vector<std::uint64_t>& ids, std::uint64_t generation, bool* drained = nullptr);

    // What to redraw since the last call: the bar (often) and the words.
    struct Changes { bool tape = false, words = false; };
    Changes TakeChanges();
private:
    void Play(Sound sound) const { if (sound_) sound_(sound); }
    void ReleaseHeldKey(double time);
    void Apply(const std::vector<Keyer::Event>& events, double time);
    bool EraseLastCharacter();
    void TrimHistory(double now);
    Keyer keyer_;
    std::function<void(Sound)> sound_;
    std::vector<Word> words_;
    std::vector<Mark> marks_;
    std::vector<double> letter_ticks_;
    std::optional<double> last_rejected_at_, deadline_;
    std::set<std::uint32_t> owned_;
    std::optional<std::uint32_t> space_code_;
    std::uint64_t generation_ = 0, next_word_ = 1;
    bool selected_ = false, protected_ = false, session_has_words_ = false;
    Changes changes_;
};

inline constexpr char kEmptyText[] = "短按空格为点，长按为划；停顿成字母", kSourceRole[] = "码", kTargetRole[] = "文";

// The side tone, one channel. Handle() may be called on one thread while another renders;
// Render takes no lock. Release the audio device kIdleShutdown seconds after the last sound.
class Sidetone {
public:
    static constexpr double kFrequency = 680, kRampSeconds = 0.005, kIdleShutdown = 20;
    static constexpr float kLevel = 0.2F, kBlipLevel = 0.12F;
    void Handle(Sound sound);
    void Render(float* out, std::size_t frames, double rate);
private:
    std::atomic<bool> keyed_{false};
    std::atomic<std::uint32_t> blip_{0}; // count * 2 + (1 when it is the reject blip)
    std::uint32_t played_ = 0;
    double tone_phase_ = 0, blip_phase_ = 0, blip_frequency_ = 0;
    std::size_t blip_remaining_ = 0, blip_total_ = 0;
    float gain_ = 0;
};
} // namespace rimes::morse
