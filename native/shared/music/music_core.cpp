// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
#include "music_core.hpp"
#include <algorithm>
#include <array>
#include <cmath>
namespace rimes::music {
namespace {
constexpr double kEarly = 0.000'01, kNear = 0.000'001, kLate = 0.06;
int PitchClass(int value) { return (value % 12 + 12) % 12; }
std::uint8_t Velocity(int value) { return static_cast<std::uint8_t>(std::min(127, std::max(0, value))); }
bool InScale(int pitch_class, Mode mode) {
    const unsigned scale = mode == Mode::Major ? 0xAB5U : 0x5ADU; // bit n: n semitones above the tonic
    return ((scale >> pitch_class) & 1U) != 0;
}
std::vector<DrumHit> ByBeat(std::vector<DrumHit> hits) {
    std::stable_sort(hits.begin(), hits.end(), [](const DrumHit& a, const DrumHit& b) { return a.beat < b.beat; });
    return hits;
}
bool Time(double now) { return std::fabs(now) < 1e12; } // also false for NaN
}

std::string Title(Mode mode) { return mode == Mode::Major ? "大调" : "小调"; }
std::string Title(Meter meter) { return meter == Meter::ThreeFour ? "3/4" : meter == Meter::FourFour ? "4/4" : "6/8"; }
std::string Title(Groove groove) {
    return groove == Groove::Rock ? "Rock" : groove == Groove::Funk ? "Funk" : groove == Groove::Shuffle ? "Shuffle" : "Half-time";
}
int BeatsPerBar(Meter meter) { return meter == Meter::SixEight ? 6 : meter == Meter::ThreeFour ? 3 : 4; }
double QuartersPerBeat(Meter meter) { return meter == Meter::SixEight ? 0.5 : 1; }
double QuartersPerBar(Meter meter) { return BeatsPerBar(meter) * QuartersPerBeat(meter); }

std::string NoteName(int note) {
    static const char* const names[] = {"C", "C♯", "D", "E♭", "E", "F", "F♯", "G", "A♭", "A", "B♭", "B"};
    return names[PitchClass(note)];
}
std::string Solfege(int note, int tonic, Mode mode) {
    static const char* const major[] = {"Do", "Di", "Re", "Ri", "Mi", "Fa", "Fi", "Sol", "Si", "La", "Li", "Ti"};
    static const char* const minor[] = {"Do", "Ra", "Re", "Me", "Mi", "Fa", "Se", "Sol", "Le", "La", "Te", "Ti"};
    return (mode == Mode::Major ? major : minor)[PitchClass(note - tonic)];
}
std::string ChordName(std::vector<std::uint8_t> notes, int tonic, Mode mode) {
    // Exact pitch-class sets only; an inversion keeps its bass note.
    struct Template { const char* suffix; unsigned set; bool lower; };
    static const Template templates[] = {
        {"", 0x091, false}, {"m", 0x089, true}, {"dim", 0x049, true}, {"aug", 0x111, false}, {"sus2", 0x085, false},
        {"sus4", 0x0A1, false}, {"maj7", 0x891, false}, {"7", 0x491, false}, {"m7", 0x489, true}, {"m(maj7)", 0x889, true},
        {"m7♭5", 0x449, true}, {"dim7", 0x249, true}, {"6", 0x291, false}, {"m6", 0x289, true}, {"add9", 0x095, false},
        {"m(add9)", 0x08D, true}, {"9", 0x495, false}, {"maj9", 0x895, false}, {"m9", 0x48D, true}, {"5", 0x081, false}};
    static const char* const upper[] = {"I", "II", "III", "IV", "V", "VI", "VII"};
    static const char* const lower[] = {"i", "ii", "iii", "iv", "v", "vi", "vii"};
    if (notes.empty()) return "—";
    const int bass = *std::min_element(notes.begin(), notes.end()) % 12;
    unsigned set = 0;
    for (const auto note : notes) set |= 1U << (note % 12);
    // The bass is tried as root first, then roots that belong to the scale.
    std::vector<int> roots;
    for (int n = 0; n < 12; ++n) if ((set >> n) & 1U) roots.push_back(n);
    const auto rank = [&](int n) { return (n == bass ? 0 : 20) + (InScale(PitchClass(n - tonic), mode) ? 0 : 10) + n; };
    std::sort(roots.begin(), roots.end(), [&](int a, int b) { return rank(a) < rank(b); });
    for (const int root : roots) {
        const unsigned relative_set = ((set >> root) | (set << (12 - root))) & 0xFFFU;
        for (const auto& chord : templates) {
            if (chord.set != relative_set) continue;
            const auto name = NoteName(root) + chord.suffix + (root == bass ? "" : "/" + NoteName(bass));
            const int relative = PitchClass(root - tonic);
            if (!InScale(relative, mode)) return name + " · 借用";
            int degree = 0;
            for (int n = 0; n < relative; ++n) degree += InScale(n, mode) ? 1 : 0;
            return name + " · " + (chord.lower ? lower : upper)[degree];
        }
    }
    return "—";
}

const std::vector<NoteKey>& NoteKeys() {
    static const std::vector<NoteKey> keys = [] {
        static const char* const codes[4][10] = {
            {"Digit1", "Digit2", "Digit3", "Digit4", "Digit5", "Digit6", "Digit7", "Digit8", "Digit9", "Digit0"},
            {"KeyQ", "KeyW", "KeyE", "KeyR", "KeyT", "KeyY", "KeyU", "KeyI", "KeyO", "KeyP"},
            {"KeyA", "KeyS", "KeyD", "KeyF", "KeyG", "KeyH", "KeyJ", "KeyK", "KeyL", "Semicolon"},
            {"KeyZ", "KeyX", "KeyC", "KeyV", "KeyB", "KeyN", "KeyM", "Comma", "Period", "Slash"}};
        static const int open[] = {43, 38, 33, 28}; // G2, D2, A1, E1; one semitone per key
        std::vector<NoteKey> result;
        for (int row = 0; row < 4; ++row) for (int fret = 0; fret < 10; ++fret) result.push_back({codes[row][fret], row, fret, open[row] + fret});
        return result;
    }();
    return keys;
}
std::optional<std::size_t> NoteKeyIndex(std::string_view code) {
    for (std::size_t i = 0; i < NoteKeys().size(); ++i) if (code == NoteKeys()[i].code) return i;
    return std::nullopt;
}
bool IsControlKey(std::string_view code) {
    return code == "Tab" || code == "Space" || code == "Escape" || code == "Enter" || code == "NumpadEnter";
}
bool KeyRouting::ShouldConsume(std::string_view code, bool down, bool shortcut, bool editing_text) {
    if (!down) {
        const auto found = owned_.find(code);
        if (found == owned_.end()) return false;
        owned_.erase(found);
        return true;
    }
    if (editing_text || shortcut) return false;
    owned_.emplace(code);
    return true;
}

int ChokeGroup(Drum drum) {
    switch (drum) {
    case Drum::ClosedHat: case Drum::PedalHat: case Drum::OpenHat: case Drum::SwishHat: return 1;
    case Drum::Crash: case Drum::CrashChoke: return 2;
    case Drum::Ride: case Drum::RideChoke: case Drum::RideShank: return 3;
    case Drum::CrashRight: case Drum::CrashRightChoke: return 4;
    default: return 0;
    }
}
std::string FillName(int variant) {
    static const char* const names[] = {"幽灵切分", "军鼓双击", "通鼓下行", "三连推进", "底鼓对答", "镲片点缀", "反拍重音", "渐强收束"};
    return names[(variant % 8 + 8) % 8];
}
std::vector<DrumHit> GroovePattern(Groove groove, Meter meter, int section) {
    const auto length = QuartersPerBar(meter);
    const bool ride = section % 2 == 1;
    std::vector<DrumHit> hits;
    const auto add = [&](double beat, Drum drum, int velocity) {
        if (beat >= 0 && beat < length) hits.push_back({beat, drum, Velocity(velocity)});
    };
    const int subdivisions = static_cast<int>(length * 2);
    for (int n = 0; n < subdivisions; ++n) {
        auto beat = n / 2.0;
        if (groove == Groove::Shuffle && n % 2 == 1) beat += 1.0 / 6;
        add(beat, ride ? (n % 4 == 0 ? Drum::RideBell : Drum::Ride) : (n == subdivisions - 1 ? Drum::OpenHat : Drum::ClosedHat), n % 2 == 0 ? 82 : 51);
    }
    add(0, Drum::Kick, 115);
    if (meter == Meter::SixEight) {
        add(1.5, Drum::Snare, 108); add(2.5, Drum::Kick, 87);
        if (groove == Groove::Funk) { add(1.25, Drum::SnareEdge, 34); add(2.25, Drum::Kick, 76); }
    } else if (groove == Groove::HalfTime) {
        add(length >= 4 ? 2 : 1.5, Drum::Snare, 108); add(length - 0.5, Drum::Kick, 88); add(1.75, Drum::SnareEdge, 32);
    } else {
        for (double beat = 1; beat < length; beat += 2) add(beat, Drum::Snare, 107);
        if (length >= 4) add(2, Drum::Kick, 101);
        if (groove == Groove::Funk) {
            add(0.75, Drum::Kick, 83); add(1.75, Drum::Kick, 96);
            add(0.875, Drum::SnareEdge, 30); add(2.75, Drum::SnareEdge, 41); add(length - 0.25, Drum::SnareEdge, 33);
        } else if (groove == Groove::Shuffle) {
            add(2.0 / 3, Drum::Kick, 70); add(length - 1.0 / 3, Drum::SnareEdge, 39);
        } else if (ride) add(length - 0.5, Drum::Kick, 88);
    }
    return ByBeat(std::move(hits));
}
std::vector<DrumHit> FillPattern(int variant, Meter meter, bool transition, int cycle) {
    const int v = (variant % 8 + 8) % 8;
    cycle = std::min(1000, std::max(0, cycle)); // its effect ends long before
    const auto length = QuartersPerBar(meter);
    std::vector<DrumHit> hits;
    const auto add = [&](double beat, Drum drum, int velocity) {
        if (beat >= 0 && beat < length) hits.push_back({beat, drum, Velocity(std::min(124, std::max(1, velocity)))});
    };
    add(0, Drum::Kick, 108);
    for (double beat = 0; beat < length; beat += 1) add(beat, Drum::PedalHat, 47); // keeps the motion under the fill
    const double spacing = v == 3 ? 1.0 / 3 : 0.25;
    const int count = static_cast<int>(std::round(length / spacing));
    for (int i = 0; i < count; ++i) {
        const auto beat = i * spacing;
        const bool last_half = beat >= length / 2, accent = i % (v == 3 ? 3 : 4) == 0;
        int velocity = accent ? 107 : i % 2 == 0 ? 76 : 43;
        auto drum = Drum::Snare;
        switch (v) {
        case 0:
            if (!last_half && i % 4 != 0 && i % 4 != 3) continue;
            drum = accent ? Drum::Snare : Drum::SnareEdge;
            break;
        case 1:
            if (i % 4 == 0) add(std::max(0.0, beat - 0.0625), Drum::SnareEdge, 29);
            velocity = i % 2 == 0 ? 100 : 61;
            break;
        case 2: drum = beat < length / 3 ? Drum::Snare : beat < length * 2 / 3 ? Drum::HighTom : Drum::LowTom; break;
        case 3:
            drum = i % 3 == 0 ? Drum::Snare : i % 3 == 1 ? Drum::HighTom : Drum::LowTom;
            velocity = i % 3 == 0 ? 108 : 66;
            break;
        case 4: drum = i % 4 == 2 ? Drum::Kick : i % 4 == 3 ? Drum::LowTom : Drum::Snare; break;
        case 5: drum = i % 4 == 0 ? Drum::Splash : last_half ? Drum::HighTom : Drum::SideStick; break;
        case 6:
            drum = i % 4 == 3 ? Drum::Snare : i % 2 == 0 ? Drum::Kick : Drum::SnareEdge;
            velocity = i % 4 == 3 ? 111 : 48;
            break;
        default:
            if (last_half) drum = i % 2 == 0 ? Drum::HighTom : Drum::LowTom;
            velocity = 37 + static_cast<int>(73 * beat / length);
        }
        if (transition) {
            velocity = std::min(119, velocity + std::min(12, cycle * 3));
            if (last_half && i % 2 == 0) add(beat + 0.125, Drum::SnareEdge, 33 + std::min(22, cycle * 3));
        }
        add(beat, drum, velocity);
    }
    return ByBeat(std::move(hits));
}

std::string DrumPerformance::FillTitle() const {
    return fill_ ? (fill_->transition ? "过渡 · " : "加花 · ") + FillName(fill_->variant) : std::string();
}
void DrumPerformance::Reset(double beat) {
    cursor_ = beat - kEarly;
    fill_.reset();
    section_ = 0;
    last_accent_ = -std::numeric_limits<double>::infinity();
}
void DrumPerformance::SetEnabled(bool enabled, double beat) {
    enabled_ = enabled;
    if (!enabled) fill_.reset();
    cursor_ = std::max(cursor_, beat - kEarly);
}
void DrumPerformance::RequestFill(double beat) {
    const auto bar = QuartersPerBar(meter), start_bar = std::floor(beat / bar) * bar;
    const auto start = (beat - start_bar) / bar >= 0.75 ? start_bar + bar : std::min(start_bar + bar, (std::floor(beat * 4) + 1) / 4);
    fill_ = Fill{start, (std::floor(start / bar) + 1) * bar, next_variant_, false};
    next_variant_ = (next_variant_ + 3) % 8; // visits all eight before repeating
}
void DrumPerformance::BeginTransition(double beat) {
    if (!fill_) RequestFill(beat);
    fill_->transition = true;
    fill_->end = std::numeric_limits<double>::infinity();
}
void DrumPerformance::ReleaseTransition(double beat) {
    if (!fill_ || !fill_->transition) return;
    const auto bar = QuartersPerBar(meter);
    fill_->end = (std::floor(std::max(beat, fill_->start) / bar) + 1) * bar;
}
std::vector<DrumHit> DrumPerformance::Advance(double beat, double seconds_per_quarter) {
    if (!(beat >= cursor_)) return {};
    const auto earliest = std::max(cursor_, beat - kLate / seconds_per_quarter), bar = QuartersPerBar(meter);
    std::vector<DrumHit> result;
    const auto fill = fill_;
    const auto last = std::max(0.0, std::floor(beat / bar));
    for (auto index = std::max(0.0, std::floor(earliest / bar)); index <= last; index += 1) {
        const auto origin = index * bar;
        const bool next_section = fill && fill->transition && origin >= fill->end;
        const auto append = [&](const std::vector<DrumHit>& hits, bool is_fill) {
            for (const auto& hit : hits) {
                const auto time = origin + hit.beat;
                if (!(time > earliest) || time > beat + kNear) continue;
                const bool in_fill = fill && time >= fill->start && time < fill->end;
                if (is_fill ? !in_fill : (!enabled_ || in_fill)) continue;
                // One downbeat accent bridges back to the groove; no double kick or crash there.
                if (fill && std::fabs(time - fill->end) < kNear && (hit.drum == Drum::Kick || hit.drum == Drum::Crash)) continue;
                result.push_back({time, hit.drum, hit.velocity, is_fill});
            }
        };
        append(GroovePattern(groove, meter, next_section ? (section_ + 1) % 2 : section_), false);
        if (fill) {
            const auto cycle = std::min(1000.0, std::max(0.0, index - std::trunc(fill->start / bar)));
            append(FillPattern(fill->variant, meter, fill->transition, static_cast<int>(cycle)), true);
        }
    }
    if (fill && beat >= fill->end) {
        if (fill->end > earliest && (fill->end < last_accent_ || fill->end > last_accent_)) {
            result.push_back({fill->end, Drum::Crash, 110, true});
            result.push_back({fill->end, Drum::Kick, 116, true});
            last_accent_ = fill->end;
        }
        if (fill->transition) section_ = (section_ + 1) % 2;
        fill_.reset();
    }
    cursor_ = beat;
    return ByBeat(std::move(result));
}

std::string Snapshot::Chord() const {
    std::vector<std::uint8_t> notes;
    for (const auto& key : pressed) notes.push_back(key.second);
    return ChordName(std::move(notes), 60 + transpose + octave_shift * 12, mode);
}
std::string Snapshot::Status() const {
    if (!error.empty()) return error;
    if (!ready) return active ? "正在准备音色" : "演奏已暂停";
    if (recording) return "录制中 · TAB 完成";
    if (looping) return "循环播放 · " + std::to_string(loop_bars) + " 小节";
    return "电音 · 即按即响";
}

void Session::Emit(Event::Kind kind, std::uint8_t note, std::uint8_t velocity, music::Drum drum) { out_.push_back({kind, note, velocity, drum}); }
std::vector<Event> Session::TakeEvents() { return std::exchange(out_, {}); }
double Session::RhythmBeat(double now) const { return std::max(0.0, (now - rhythm_origin_) / Quarter()); }

void Session::SetActive(bool active) {
    if (state_.active == active) return;
    state_.active = active;
    state_.ready = false;
    if (active) { state_.error.clear(); Emit(Event::Kind::Start); return; }
    Stop();
    Emit(Event::Kind::Stop);
}
void Session::AudioReady(double now) {
    if (!state_.active || state_.ready || !Time(now)) return;
    state_.ready = true;
    state_.error.clear();
    audio_ready_at_ = rhythm_origin_ = now;
}
void Session::AudioFailed(std::string_view reason) {
    if (!state_.active) return;
    state_.ready = false;
    state_.error = "音频启动失败：" + std::string(reason);
}
bool Session::Key(std::string_view code, bool down, bool repeat, double now) {
    const auto note_key = NoteKeyIndex(code);
    if (!state_.active || (!note_key && !IsControlKey(code))) return false;
    // Keys pressed while the sound was loading are taken, but not played late in a burst.
    if (!state_.ready || !Time(now) || now < audio_ready_at_) return true;
    AdvanceInternal(now);
    if (note_key) {
        const auto held = held_keys_.find(*note_key);
        if (down) {
            const int midi = NoteKeys()[*note_key].note + state_.transpose + state_.octave_shift * 12;
            if (repeat || held != held_keys_.end() || midi < 0 || midi > 127) return true;
            const Held fresh{static_cast<std::uint8_t>(midi), ++voice_sequence_};
            held_keys_.emplace(*note_key, fresh);
            BeginVoice(fresh);
            if (state_.recording && recording_started_) {
                recording_voices_.insert(fresh.voice);
                Append({0, Recorded::Kind::On, fresh.note, 0, fresh.voice, music::Drum::Kick}, now);
            }
        } else if (held != held_keys_.end()) {
            const auto old = held->second;
            held_keys_.erase(held);
            EndVoice(old);
            if (state_.recording && recording_started_ && recording_voices_.erase(old.voice))
                Append({0, Recorded::Kind::Off, 0, 0, old.voice, music::Drum::Kick}, now);
        }
    } else if (down) {
        if (repeat || !held_controls_.emplace(code).second) return true;
        if (code == "Tab") ToggleRecordingInternal(now);
        else if (code == "Escape") Stop();
        else if (code == "Space") {
            // Space also brings the drummer back.
            if (!state_.drums) ToggleDrumsInternal(now);
            if (!rhythm_.HasScheduledWork() && !state_.recording && tracks_.empty()) ResetRhythm(now);
            space_down_at_ = now;
            space_became_transition_ = false;
            rhythm_.RequestFill(RhythmBeat(now));
        } else ToggleDrumsInternal(now);
    } else {
        const auto held = held_controls_.find(code);
        if (held != held_controls_.end()) held_controls_.erase(held);
        if (code == "Space") {
            if (space_became_transition_) rhythm_.ReleaseTransition(RhythmBeat(now));
            space_down_at_.reset();
        }
    }
    FinishAtEventLimit(now);
    return true;
}
void Session::Advance(double now) { if (Time(now)) AdvanceInternal(now); }
bool Session::NeedsTimer() const {
    return state_.active && state_.ready && (state_.recording || state_.looping || rhythm_.HasScheduledWork() || space_down_at_);
}
void Session::SetBPM(int bpm, double now) {
    if (!state_.CanChangeTiming() || !Time(now)) return;
    state_.bpm = std::min(kMaximumBPM, std::max(kMinimumBPM, bpm));
    ResetRhythm(now);
}
void Session::SetMeter(Meter meter, double now) {
    if (!state_.CanChangeTiming() || !Time(now)) return;
    state_.meter = meter;
    ResetRhythm(now);
}
bool Session::Shiftable(int shift) const {
    return std::all_of(NoteKeys().begin(), NoteKeys().end(), [&](const NoteKey& key) { return key.note + shift >= 0 && key.note + shift <= 127; });
}
void Session::SetTranspose(int semitones) {
    if (std::abs(semitones) <= 1000 && Shiftable(semitones + state_.octave_shift * 12)) state_.transpose = semitones;
}
void Session::SetOctaveShift(int octaves) {
    if (std::abs(octaves) <= 100 && Shiftable(state_.transpose + octaves * 12)) state_.octave_shift = octaves;
}
void Session::ToggleDrums(double now) { if (state_.active && state_.ready && Time(now)) ToggleDrumsInternal(now); }
void Session::ToggleRecording(double now) {
    if (!state_.active || !state_.ready || !Time(now)) return;
    AdvanceInternal(now);
    ToggleRecordingInternal(now);
}
void Session::ToggleMute(int id) {
    for (auto& track : tracks_) if (track.id == id) {
        track.muted = !track.muted;
        if (track.muted) ReleasePlayback(track);
        else track.index = 0; // the next Advance rebuilds what sounds now
    }
}
void Session::RemoveTrack(int id) {
    if (state_.recording) return;
    const auto track = std::find_if(tracks_.begin(), tracks_.end(), [&](const Track& item) { return item.id == id; });
    if (track == tracks_.end()) return;
    ReleasePlayback(*track);
    tracks_.erase(track);
    state_.looping = !tracks_.empty();
}
void Session::Stop() {
    Emit(Event::Kind::Silence);
    held_keys_.clear(); held_controls_.clear(); voices_.clear(); recording_voices_.clear();
    tracks_.clear(); events_.clear();
    recording_started_ = space_became_transition_ = false;
    space_down_at_.reset();
    state_.recording = state_.looping = state_.drums = state_.transitioning = false;
    state_.beat = 1;
    state_.fill_title.clear();
    rhythm_.Disable();
    rhythm_.Reset();
}

void Session::BeginVoice(const Held& held) {
    auto& owners = voices_[held.note];
    if (owners.empty()) Emit(Event::Kind::NoteOn, held.note, kNoteVelocity);
    owners.insert(held.voice);
}
void Session::EndVoice(const Held& held) {
    const auto owners = voices_.find(held.note);
    if (owners == voices_.end() || !owners->second.erase(held.voice) || !owners->second.empty()) return;
    voices_.erase(owners);
    Emit(Event::Kind::NoteOff, held.note);
}
void Session::ReleasePlayback(Track& track) {
    for (const auto& voice : track.voices) EndVoice(voice.second);
    track.voices.clear();
}
void Session::ToggleRecordingInternal(double now) {
    if (state_.recording) {
        if (recording_started_) FinishRecording(now);
        else { state_.recording = false; events_.clear(); recording_voices_.clear(); }
        return;
    }
    if (tracks_.size() >= kMaximumTracks) return;
    events_.clear(); recording_voices_.clear();
    state_.recording = true;
    recording_started_ = false;
    if (!tracks_.empty()) { // the second track waits for the next start of the first
        const auto length = tracks_[0].length * Quarter();
        record_origin_ = tracks_[0].origin + std::max(0.0, std::ceil((now - tracks_[0].origin) / length - kNear)) * length;
    } else { record_origin_ = now; ResetRhythm(now); }
    if (now >= record_origin_) StartRecordingVoices();
}
void Session::StartRecordingVoices() {
    if (!state_.recording || recording_started_) return;
    recording_started_ = true;
    std::vector<Held> held;
    for (const auto& key : held_keys_) held.push_back(key.second);
    std::sort(held.begin(), held.end(), [](const Held& a, const Held& b) { return a.voice < b.voice; });
    for (const auto& note : held) {
        recording_voices_.insert(note.voice);
        Append({0, Recorded::Kind::On, note.note, 0, note.voice, music::Drum::Kick}, record_origin_);
    }
}
void Session::Append(Recorded event, double now) {
    if (!state_.recording || !recording_started_ || now < record_origin_) return;
    event.beat = std::max(0.0, (now - record_origin_) / Quarter());
    events_.push_back(event);
}
void Session::FinishRecording(double now) {
    if (!recording_started_) return;
    const auto elapsed = std::max(0.0, now - record_origin_), per_bar = QuartersPerBar(state_.meter);
    for (const auto voice : recording_voices_) Append({0, Recorded::Kind::Off, 0, 0, voice, music::Drum::Kick}, now);
    recording_voices_.clear();
    std::stable_sort(events_.begin(), events_.end(), [](const Recorded& a, const Recorded& b) { return a.beat < b.beat; });
    const auto bars = !tracks_.empty() ? std::round(tracks_[0].length / per_bar)
        : std::min<double>(kMaximumLoopBars, std::max(1.0, std::ceil(elapsed / Bar() - kNear)));
    const auto length = bars * per_bar;
    if (!events_.empty()) {
        auto activity = Activity(events_, length);
        tracks_.push_back({next_track_++, std::move(events_), record_origin_ + length * Quarter(), length, std::move(activity), false, 0, 0, {}});
    }
    events_.clear();
    state_.recording = recording_started_ = false;
    state_.looping = !tracks_.empty();
}
void Session::FinishAtEventLimit(double now) {
    if (state_.recording && recording_started_ && events_.size() >= kMaximumEvents - NoteKeys().size()) FinishRecording(now);
}
void Session::AdvanceInternal(double now) {
    if (!state_.active || !state_.ready) return;
    if (state_.recording && now >= record_origin_) {
        StartRecordingVoices();
        const auto duration = tracks_.empty() ? kMaximumLoopBars * Bar() : tracks_[0].length * Quarter();
        if (now >= record_origin_ + duration) FinishRecording(record_origin_ + duration);
    }
    AdvancePlayback(now);
    AdvanceFill(now);
    FinishAtEventLimit(now);
    if (rhythm_.HasScheduledWork() || state_.recording || state_.looping) {
        const auto beat = static_cast<std::int64_t>(std::max(0.0, now - rhythm_origin_) / (Quarter() * QuartersPerBeat(state_.meter)));
        state_.beat = static_cast<int>(beat % BeatsPerBar(state_.meter)) + 1;
    }
}
void Session::AdvancePlayback(double now) {
    for (auto& track : tracks_) {
        if (now < track.origin || !(track.length > 0)) continue;
        const auto beat = (now - track.origin) / Quarter();
        const auto cycle = static_cast<std::int64_t>(beat / track.length);
        if (cycle > track.cycle) { ReleasePlayback(track); track.cycle = cycle; track.index = 0; }
        const auto within = beat - static_cast<double>(cycle) * track.length;
        // Notes that began and ended between two ticks are skipped, not played late.
        std::map<std::uint64_t, std::uint8_t> desired;
        for (const auto& voice : track.voices) desired[voice.first] = voice.second.note;
        for (; track.index < track.events.size() && track.events[track.index].beat <= within + kNear; ++track.index) {
            const auto& event = track.events[track.index];
            if (event.kind == Recorded::Kind::On) desired[event.voice] = event.note;
            else if (event.kind == Recorded::Kind::Off) desired.erase(event.voice);
            else if (state_.drums && !track.muted && (within - event.beat) * Quarter() <= kLate)
                Emit(Event::Kind::Drum, 0, event.velocity, event.drum);
        }
        if (track.muted) continue;
        for (auto voice = track.voices.begin(); voice != track.voices.end();) {
            if (desired.count(voice->first)) { ++voice; continue; }
            EndVoice(voice->second);
            voice = track.voices.erase(voice);
        }
        for (const auto& [voice, note] : desired) {
            if (track.voices.count(voice)) continue;
            const Held held{note, ++voice_sequence_};
            track.voices.emplace(voice, held);
            BeginVoice(held);
        }
    }
}
void Session::ToggleDrumsInternal(double now) {
    if (!state_.drums && !state_.recording && tracks_.empty() && !rhythm_.HasScheduledWork()) ResetRhythm(now);
    state_.drums = !state_.drums;
    rhythm_.SetEnabled(state_.drums, RhythmBeat(now));
    if (!state_.drums) {
        space_down_at_.reset();
        space_became_transition_ = false;
        Emit(Event::Kind::SilenceDrums);
    }
    AdvanceFill(now);
}
void Session::ResetRhythm(double now) {
    rhythm_origin_ = now;
    rhythm_.meter = state_.meter;
    rhythm_.groove = state_.groove;
    rhythm_.Reset();
    state_.beat = 1;
}
void Session::AdvanceFill(double now) {
    const auto beat = RhythmBeat(now);
    if (space_down_at_ && now >= *space_down_at_ + kTransitionHold && !space_became_transition_) {
        space_became_transition_ = true;
        rhythm_.BeginTransition(beat);
    }
    for (const auto& hit : rhythm_.Advance(beat, Quarter())) {
        Emit(Event::Kind::Drum, 0, hit.velocity, hit.drum);
        // Only fills are recorded; the groove goes on by itself and would double.
        if (state_.recording && hit.fill)
            Append({0, Recorded::Kind::Drum, 0, hit.velocity, 0, hit.drum}, rhythm_origin_ + hit.beat * Quarter());
    }
    state_.transitioning = rhythm_.CurrentFill() && rhythm_.CurrentFill()->transition;
    state_.fill_title = rhythm_.FillTitle();
    state_.groove_section = rhythm_.Section();
}
std::vector<int> Session::Activity(const std::vector<Recorded>& events, double length) {
    std::vector<int> bins(32, 0);
    for (const auto& event : events) {
        if (event.kind == Recorded::Kind::Off) continue;
        const auto bin = std::min(31.0, std::max(0.0, event.beat / std::max(1.0, length) * 32));
        ++bins[static_cast<std::size_t>(bin)];
    }
    return bins;
}
Snapshot Session::View(double now) const {
    auto view = state_;
    if (!Time(now)) now = 0;
    const int root = 60 + state_.transpose + state_.octave_shift * 12;
    const auto per_bar = QuartersPerBar(state_.meter);
    const auto steps = [](double part) { return std::floor(part * 64) / 64; };
    view.root_name = NoteName(root);
    view.octave = root / 12 - 1;
    for (const auto& voice : voices_) view.active_notes.push_back(voice.first);
    for (const auto& key : held_keys_) view.pressed.emplace(key.first, key.second.note);
    for (const auto& track : tracks_) {
        const auto beat = std::max(0.0, (now - track.origin) / Quarter());
        view.loops.push_back({track.id, static_cast<int>(std::round(track.length / per_bar)), false, now < track.origin, track.muted,
                              steps(std::fmod(beat, track.length) / track.length), track.activity});
    }
    if (state_.recording) {
        const auto elapsed = std::max(0.0, now - record_origin_);
        const auto length = tracks_.empty() ? std::min<double>(kMaximumLoopBars + 1, std::max(1.0, std::ceil(elapsed / Bar()))) * per_bar : tracks_[0].length;
        view.loops.push_back({next_track_, static_cast<int>(std::round(length / per_bar)), true, !recording_started_, false,
                              steps(std::min(1.0, elapsed / Quarter() / length)), Activity(events_, length)});
    }
    view.loop_bars = view.loops.empty() ? 0 : view.loops[0].bars;
    return view;
}
} // namespace rimes::music
