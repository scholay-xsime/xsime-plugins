// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
#include "morse_core.hpp"
#include <algorithm>
#include <cmath>
namespace rimes::morse {
namespace {
constexpr double kTwoPi = 6.283185307179586476925286766559;
std::string Written(const Symbols& symbols) {
    std::string text;
    for (const auto symbol : symbols) text += symbol == Symbol::Dot ? '.' : '-';
    return text;
}
bool TypesText(char32_t c) { // not a control or format character, not a function key
    const bool format = c == 0xAD || (c >= 0x600 && c <= 0x605) || c == 0x61C || c == 0x6DD || c == 0x70F || c == 0x890 || c == 0x891 ||
                        c == 0x8E2 || c == 0x180E ||
                        (c >= 0x200B && c <= 0x200F) || (c >= 0x202A && c <= 0x202E) || (c >= 0x2060 && c <= 0x206F && c != 0x2065);
    return c >= 0x20 && !(c >= 0x7F && c <= 0x9F) && !format && c < 0xF700;
}
}
const std::vector<Code>& Alphabet() {
    static const std::vector<Code> table = {
        {".-", 'A'}, {"-...", 'B'}, {"-.-.", 'C'}, {"-..", 'D'}, {".", 'E'}, {"..-.", 'F'}, {"--.", 'G'}, {"....", 'H'},
        {"..", 'I'}, {".---", 'J'}, {"-.-", 'K'}, {".-..", 'L'}, {"--", 'M'}, {"-.", 'N'}, {"---", 'O'}, {".--.", 'P'},
        {"--.-", 'Q'}, {".-.", 'R'}, {"...", 'S'}, {"-", 'T'}, {"..-", 'U'}, {"...-", 'V'}, {".--", 'W'}, {"-..-", 'X'},
        {"-.--", 'Y'}, {"--..", 'Z'}, {"-----", '0'}, {".----", '1'}, {"..---", '2'}, {"...--", '3'}, {"....-", '4'},
        {".....", '5'}, {"-....", '6'}, {"--...", '7'}, {"---..", '8'}, {"----.", '9'}, {".-.-.-", '.'}, {"--..--", ','},
        {"..--..", '?'}, {".----.", '\''}, {"-.-.--", '!'}, {"-..-.", '/'}, {"-.--.", '('}, {"-.--.-", ')'}, {".-...", '&'},
        {"---...", ':'}, {"-.-.-.", ';'}, {"-...-", '='}, {".-.-.", '+'}, {"-....-", '-'}, {"..--.-", '_'}, {".-..-.", '"'},
        {"...-..-", '$'}, {".--.-.", '@'}};
    return table;
}
char CharacterFor(const Symbols& symbols) {
    const auto text = Written(symbols);
    for (const auto& code : Alphabet()) if (text == code.symbols) return code.character;
    return 0;
}
bool IsErrorSign(const Symbols& symbols) {
    return symbols.size() >= 8 && std::all_of(symbols.begin(), symbols.end(), [](Symbol s) { return s == Symbol::Dot; });
}
bool HasContinuation(const Symbols& symbols) {
    const auto prefix = Written(symbols);
    return std::any_of(Alphabet().begin(), Alphabet().end(), [&](const Code& code) {
        const std::string_view text = code.symbols;
        return text.size() > prefix.size() && text.substr(0, prefix.size()) == prefix;
    });
}
const std::vector<Timing>& Timings() {
    static const std::vector<Timing> timings = {
        {"slow", "慢速", 0.28, 0.75, 1.9}, {"standard", "标准", 0.20, 0.48, 1.25}, {"fast", "快速", 0.15, 0.32, 0.85}};
    return timings;
}
const Timing& TimingFor(std::string_view id) {
    for (const auto& timing : Timings()) if (id == timing.id) return timing;
    return Timings()[1];
}
std::string TimingToolTip(const Timing& timing) {
    const auto ms = [](double seconds) { return std::to_string(static_cast<int>(seconds * 1000)); };
    return "速度：长于 " + ms(timing.dash_threshold) + " ms 为划，停顿 " + ms(timing.letter_gap) + " ms 成字母，" +
           ms(timing.word_gap) + " ms 结束单词";
}

bool Keyer::Press(double time) {
    if (press_started_at_) return false;
    press_started_at_ = time;
    return true;
}
std::optional<Symbol> Keyer::Release(double time) {
    if (!press_started_at_) return std::nullopt;
    const auto symbol = time - *press_started_at_ >= timing_.dash_threshold ? Symbol::Dash : Symbol::Dot;
    press_started_at_.reset();
    last_release_at_ = time;
    pending_.push_back(symbol);
    return symbol;
}
Keyer::Event Keyer::CommitLetter() {
    Event event{EventKind::Letter, 0, std::move(pending_)};
    pending_.clear();
    if (IsErrorSign(event.symbols)) { event.kind = EventKind::Erase; return event; }
    event.character = CharacterFor(event.symbols);
    if (event.character) word_open_ = true;
    return event;
}
std::vector<Keyer::Event> Keyer::Advance(double time) {
    std::vector<Event> events;
    if (press_started_at_ || !last_release_at_) return events;
    const auto silence = time - *last_release_at_;
    if (!pending_.empty() && silence >= timing_.letter_gap) events.push_back(CommitLetter());
    if (word_open_ && pending_.empty() && silence >= timing_.word_gap) {
        word_open_ = false;
        events.push_back({EventKind::WordBreak, 0, {}});
    }
    return events;
}
std::vector<Keyer::Event> Keyer::Flush() {
    std::vector<Event> events;
    press_started_at_.reset();
    if (!pending_.empty()) events.push_back(CommitLetter());
    if (word_open_) { word_open_ = false; events.push_back({EventKind::WordBreak, 0, {}}); }
    return events;
}
bool Keyer::DropLastSymbol() {
    if (pending_.empty()) return false;
    pending_.pop_back();
    return true;
}
void Keyer::Reset() {
    pending_.clear();
    press_started_at_.reset(); last_release_at_.reset();
    word_open_ = false;
}
std::optional<double> Keyer::NextDeadline() const {
    if (press_started_at_ || !last_release_at_) return std::nullopt;
    if (!pending_.empty()) return *last_release_at_ + timing_.letter_gap;
    if (word_open_) return *last_release_at_ + timing_.word_gap;
    return std::nullopt;
}

namespace bar {
double CombineWidth(const Symbols& pending) {
    auto width = kCombinePadding;
    for (const auto symbol : pending) width += symbol == Symbol::Dot ? kDotAdvance : kDashAdvance;
    return std::max(kCombineMinimumWidth, width);
}
std::string MappingText(const TapeSnapshot& snapshot) {
    if (snapshot.last_rejected && snapshot.pending.empty()) return "✕";
    if (snapshot.candidate) return std::string(1, snapshot.candidate);
    return snapshot.dead_end ? "?" : "·";
}
std::string AccessibilityText(const TapeSnapshot& snapshot) {
    std::string text = snapshot.pending.empty() ? "无待组合电码" : "待组合";
    for (const auto symbol : snapshot.pending) text += symbol == Symbol::Dot ? " 点" : " 划";
    if (snapshot.candidate) text += std::string("，对应 ") + snapshot.candidate;
    return text + (snapshot.pressed ? "，按键按下" : "");
}
Tape TapePicture(const TapeSnapshot& snapshot) {
    const auto phase = [](double time) { return std::fmod(time, kSweepPeriod) / kSweepPeriod; };
    Tape tape;
    tape.cursor = phase(snapshot.now);
    // The gap just ahead of the cursor is where the oldest marks are wiped.
    const auto since = snapshot.now - kSweepPeriod * (1 - kWipedPart);
    for (const auto& mark : snapshot.marks) {
        const auto end = mark.end.value_or(snapshot.now);
        if (!(end > since)) continue;
        const bool dash = mark.symbol ? *mark.symbol == Symbol::Dash : snapshot.press_is_dash;
        for (auto at = std::max(mark.start, since); at < end;) {
            const auto stop = std::min(end, (std::floor(at / kSweepPeriod) + 1) * kSweepPeriod);
            const auto right = phase(stop);
            tape.marks.push_back({phase(at), right > 0 ? right : 1, dash}); // an end on the wrap is the right edge
            if (!(stop > at)) break;
            at = stop;
        }
    }
    for (const auto tick : snapshot.letter_ticks) if (tick > since) tape.ticks.push_back(phase(tick));
    return tape;
}
}

Workspace::Workspace(std::string_view timing_id, std::function<void(Sound)> sound)
    : keyer_(TimingFor(timing_id)), sound_(std::move(sound)) {}
void Workspace::SetSelected(bool selected, double time) {
    if (selected_ == selected) return;
    selected_ = selected;
    if (!selected) { ReleaseHeldKey(time); Play(Sound::Shutdown); }
    changes_.words = true;
}
void Workspace::SetProtected(bool on) {
    if (protected_ == on) return;
    protected_ = on;
    if (on) { Reset(); Play(Sound::Shutdown); }
    changes_.words = true;
}
void Workspace::Pause(double time) { ReleaseHeldKey(time); changes_.tape = true; }
void Workspace::Reset() {
    deadline_.reset(); last_rejected_at_.reset();
    keyer_.Reset();
    words_.clear(); marks_.clear(); letter_ticks_.clear(); owned_.clear();
    session_has_words_ = false;
    Play(Sound::KeyUp);
    ++generation_;
    changes_ = {true, true};
}
bool Workspace::KeyDown(Key key, std::uint32_t code, bool repeat, bool shortcut, char32_t character, double time) {
    if (!Active() || shortcut) return false;
    if (key == Key::Backspace) return EraseOne();
    // Letters typed while keying would land in the hidden source rail; swallow them.
    if (key == Key::Other && !TypesText(character)) return false;
    owned_.insert(code);
    if (key == Key::Space) space_code_ = code;
    if (key == Key::Space && !repeat) Press(time);
    return true;
}
bool Workspace::KeyUp(std::uint32_t code, double time) {
    if (!owned_.erase(code)) return false;
    if (code == space_code_) Release(time);
    return true;
}
void Workspace::Press(double time) {
    if (!Active() || !keyer_.Press(time)) return;
    deadline_.reset();
    marks_.push_back({time, std::nullopt, std::nullopt});
    TrimHistory(time);
    Play(Sound::KeyDown);
    changes_.tape = true;
}
void Workspace::Release(double time) {
    const auto symbol = keyer_.Release(time);
    if (!symbol) return;
    Play(Sound::KeyUp);
    if (!marks_.empty() && !marks_.back().end) { marks_.back().end = time; marks_.back().symbol = symbol; }
    deadline_ = keyer_.NextDeadline();
    changes_.tape = true;
}
void Workspace::ReleaseHeldKey(double time) {
    if (keyer_.Pressed()) Release(time);
    owned_.clear();
    Play(Sound::KeyUp);
}
void Workspace::Advance(double time) {
    if (!deadline_ || time < *deadline_) return;
    Apply(keyer_.Advance(time), time);
    deadline_ = keyer_.NextDeadline();
}
bool Workspace::EraseOne() {
    if (!Active()) return false;
    if (keyer_.DropLastSymbol()) {
        if (keyer_.Pending().empty()) deadline_.reset();
        changes_.tape = true;
        return true;
    }
    if (!EraseLastCharacter()) return false;
    changes_.words = true;
    return true;
}
bool Workspace::EraseLastCharacter() {
    if (words_.empty()) return false;
    auto& word = words_.back();
    word.text.pop_back();
    word.closed = false;
    if (word.text.empty() || word.text == " ") words_.pop_back();
    ++generation_;
    return true;
}
void Workspace::Apply(const std::vector<Keyer::Event>& events, double time) {
    if (events.empty()) return;
    for (const auto& event : events) {
        if (event.kind == Keyer::EventKind::Letter && !event.character) {
            last_rejected_at_ = time;
            Play(Sound::Reject);
        } else if (event.kind == Keyer::EventKind::Letter) {
            if (words_.empty() || words_.back().closed) {
                words_.push_back({next_word_++, session_has_words_ ? " " : "", false});
                session_has_words_ = true;
            }
            words_.back().text += event.character;
            letter_ticks_.push_back(time);
            Play(Sound::Letter);
            changes_.words = true;
        } else if (event.kind == Keyer::EventKind::Erase) {
            (void)EraseLastCharacter();
            Play(Sound::Reject);
            changes_.words = true;
        } else if (!words_.empty() && !words_.back().closed) {
            words_.back().closed = true;
            changes_.words = true;
        }
    }
    TrimHistory(time);
    changes_.tape = true;
}
void Workspace::TrimHistory(double now) {
    const auto horizon = now - kSweepPeriod;
    marks_.erase(std::remove_if(marks_.begin(), marks_.end(), [&](const Mark& mark) { return mark.end.value_or(now) < horizon; }), marks_.end());
    letter_ticks_.erase(std::remove_if(letter_ticks_.begin(), letter_ticks_.end(), [&](double tick) { return tick < horizon; }), letter_ticks_.end());
}
bool Workspace::SetTiming(std::string_view id) {
    const auto& timing = TimingFor(id);
    if (id != timing.id) return false;
    keyer_.SetTiming(timing);
    deadline_ = keyer_.NextDeadline();
    changes_.words = true;
    return true;
}
TapeSnapshot Workspace::Tape(double now) const {
    TapeSnapshot snapshot;
    snapshot.now = now;
    for (const auto& mark : marks_) if (mark.end.value_or(now) >= now - kSweepPeriod) snapshot.marks.push_back(mark);
    for (const auto tick : letter_ticks_) if (tick >= now - kSweepPeriod) snapshot.letter_ticks.push_back(tick);
    snapshot.pending = keyer_.Pending();
    snapshot.candidate = CharacterFor(snapshot.pending);
    snapshot.dead_end = !snapshot.pending.empty() && !snapshot.candidate && !HasContinuation(snapshot.pending) && !IsErrorSign(snapshot.pending);
    snapshot.pressed = keyer_.Pressed();
    snapshot.press_is_dash = snapshot.pressed && now - *keyer_.PressStartedAt() >= CurrentTiming().dash_threshold;
    snapshot.last_rejected = last_rejected_at_ && now - *last_rejected_at_ < kRejectedSeconds;
    return snapshot;
}
bool Workspace::Animating(double now) const {
    if (!Active()) return false;
    return keyer_.Pressed() || (last_rejected_at_ && now - *last_rejected_at_ < kRejectedSeconds) ||
           std::any_of(marks_.begin(), marks_.end(), [&](const Mark& mark) { return mark.end.value_or(now) > now - kSweepPeriod; });
}
std::string Workspace::OutputText() const {
    std::string text;
    for (const auto& word : words_) text += word.text;
    return text;
}
std::string Workspace::Status() const {
    if (protected_) return "受保护状态下暂停";
    if (keyer_.Pressed()) return "按住中";
    if (!keyer_.Pending().empty()) return "停顿即成字母";
    const bool open = std::any_of(words_.begin(), words_.end(), [](const Word& word) { return !word.closed; });
    return open ? "停顿更久即结束单词" : "短按空格为点，长按为划";
}
bool Workspace::PrepareDelivery(double time) {
    if (!Active()) return false;
    if (!keyer_.Pressed()) { deadline_.reset(); Apply(keyer_.Flush(), time); }
    return !Deliverable().empty();
}
std::vector<Word> Workspace::Deliverable() const {
    if (!Active()) return {};
    return {words_.begin(), std::find_if(words_.begin(), words_.end(), [](const Word& word) { return !word.closed; })};
}
bool Workspace::Incomplete() const {
    return Active() && (keyer_.Pressed() || !keyer_.Pending().empty() ||
                        std::any_of(words_.begin(), words_.end(), [](const Word& word) { return !word.closed; }));
}
bool Workspace::Consume(const std::vector<std::uint64_t>& ids, std::uint64_t generation, bool* drained) {
    if (drained) *drained = false;
    if (generation != generation_) return false;
    const auto end = std::remove_if(words_.begin(), words_.end(), [&](const Word& word) {
        return word.closed && std::find(ids.begin(), ids.end(), word.id) != ids.end(); });
    if (end == words_.end()) return false;
    words_.erase(end, words_.end());
    ++generation_;
    changes_.words = true;
    if (drained) *drained = words_.empty() && keyer_.Pending().empty() && !keyer_.Pressed();
    return true;
}
Workspace::Changes Workspace::TakeChanges() {
    const auto changes = changes_;
    changes_ = {};
    return changes;
}

void Sidetone::Handle(Sound sound) {
    switch (sound) {
    case Sound::KeyDown: keyed_ = true; break;
    case Sound::KeyUp: case Sound::Shutdown: keyed_ = false; break;
    case Sound::Letter: case Sound::Reject:
        blip_ = ((blip_.load() | 1U) + 1U) | (sound == Sound::Reject ? 1U : 0U);
        break;
    }
}
void Sidetone::Render(float* out, std::size_t frames, double rate) {
    if (!out || !(rate >= 1) || !std::isfinite(rate)) return;
    const auto blip = blip_.load();
    if (blip != played_) {
        const bool reject = (blip & 1U) != 0;
        played_ = blip;
        blip_frequency_ = reject ? 220 : 1320;
        blip_total_ = std::max<std::size_t>(1, static_cast<std::size_t>((reject ? 0.09 : 0.035) * rate));
        blip_remaining_ = blip_total_;
        blip_phase_ = 0;
    }
    const bool keyed = keyed_;
    const auto step = static_cast<float>(1 / (kRampSeconds * rate));
    const auto tone_increment = kTwoPi * kFrequency / rate, blip_increment = kTwoPi * blip_frequency_ / rate;
    for (std::size_t i = 0; i < frames; ++i) {
        gain_ = keyed ? std::min(1.0F, gain_ + step) : std::max(0.0F, gain_ - step);
        auto value = static_cast<float>(std::sin(tone_phase_)) * gain_ * kLevel;
        tone_phase_ += tone_increment;
        if (tone_phase_ > kTwoPi) tone_phase_ -= kTwoPi;
        if (blip_remaining_) {
            // A raised-cosine envelope: no click at either end.
            const auto progress = static_cast<double>(blip_total_ - blip_remaining_) / static_cast<double>(blip_total_);
            const auto envelope = static_cast<float>(0.5 - 0.5 * std::cos(kTwoPi * progress));
            value += static_cast<float>(std::sin(blip_phase_)) * envelope * kBlipLevel;
            blip_phase_ += blip_increment;
            --blip_remaining_;
        }
        out[i] = value;
    }
}
} // namespace rimes::morse
