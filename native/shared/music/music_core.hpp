// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
//
// Music plug-in without a window or sound: keyboard map, chord names, drum patterns, and the
// session with two loop tracks. Port of native/macos/BufferMusic{Theory,Rhythm,Session,Plugin}.swift.
// The caller supplies: physical key events with their time (seconds on one monotonic clock), a call
// to Session::Advance about every 3 ms while Session::NeedsTimer(), and playback of the events that
// TakeEvents() returns after every call (music_synth.hpp can do that). One thread at a time.
#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rimes::music {
inline constexpr char kPluginID[] = "builtin.music";

enum class Mode { Major, Minor };
enum class Meter { ThreeFour, FourFour, SixEight };
enum class Groove { Rock, Funk, Shuffle, HalfTime };
std::string Title(Mode mode);     // 大调, 小调
std::string Title(Meter meter);   // 3/4 …
std::string Title(Groove groove);
int BeatsPerBar(Meter meter);
double QuartersPerBeat(Meter meter);
double QuartersPerBar(Meter meter);

// Theory
std::string NoteName(int note);   // "E♭"
std::string Solfege(int note, int tonic, Mode mode);
std::string ChordName(std::vector<std::uint8_t> notes, int tonic, Mode mode); // "Am7 · i", "—" when none

// Keyboard: four rows of ten keys, high string first, by W3C KeyboardEvent.code ("KeyQ"), that is by
// place on the keyboard, not by the letter the layout prints there.
struct NoteKey { const char* code; int row, fret, note; };
const std::vector<NoteKey>& NoteKeys();
std::optional<std::size_t> NoteKeyIndex(std::string_view code);
// Tab records, Space fills, Escape stops everything, Enter / NumpadEnter switches the drummer.
bool IsControlKey(std::string_view code);

// Which key events the focused music panel keeps for itself. `shortcut` is Ctrl, Alt or the system key.
// A key it took on key-down is its own on key-up too.
class KeyRouting {
public:
    bool ShouldConsume(std::string_view code, bool down, bool shortcut, bool editing_text);
    void Reset() { owned_.clear(); }
private:
    std::set<std::string, std::less<>> owned_;
};

// Order is the note order of the AVL drum map from 36, which differs from General MIDI.
enum class Drum {
    Kick, SideStick, Snare, Clap, SnareEdge, LowTom, ClosedHat, FloorTomEdge, PedalHat, HighTom, OpenHat, TomEdge, SwishHat,
    Crash, CrashChoke, Ride, RideChoke, RideBell, Tambourine, Splash, Cowbell, CrashRight, CrashRightChoke, RideShank,
    CrashLarge, Maracas
};
inline constexpr int kDrumCount = 26;
inline int DrumNote(Drum drum) { return 36 + static_cast<int>(drum); }
int ChokeGroup(Drum drum); // 0: none

struct DrumHit {
    double beat; // quarter notes
    Drum drum;
    std::uint8_t velocity;
    bool fill = false;
};
std::vector<DrumHit> GroovePattern(Groove groove, Meter meter, int section);
std::vector<DrumHit> FillPattern(int variant, Meter meter, bool transition, int cycle = 0);
std::string FillName(int variant);

// Quarter-note clock. Late ticks drop what is over instead of playing it in a burst.
class DrumPerformance {
public:
    struct Fill { double start, end; int variant; bool transition; };
    Meter meter = Meter::FourFour;
    Groove groove = Groove::Rock;
    void Reset(double beat = 0);
    void SetEnabled(bool enabled, double beat);
    void Disable() { enabled_ = false; }
    void RequestFill(double beat);
    void BeginTransition(double beat);
    void ReleaseTransition(double beat);
    std::vector<DrumHit> Advance(double beat, double seconds_per_quarter);
    bool HasScheduledWork() const { return enabled_ || fill_; }
    const std::optional<Fill>& CurrentFill() const { return fill_; }
    int Section() const { return section_; }
    std::string FillTitle() const;
private:
    bool enabled_ = false;
    int section_ = 0, next_variant_ = 0;
    std::optional<Fill> fill_;
    double cursor_ = -0.000'01, last_accent_ = -std::numeric_limits<double>::infinity();
};

struct Event {
    // Start: open the device, then call AudioReady or AudioFailed. Silence: cut everything now.
    // Stop: close the device.
    enum class Kind { Start, NoteOn, NoteOff, Drum, SilenceDrums, Silence, Stop };
    Kind kind;
    std::uint8_t note = 0, velocity = 0;
    music::Drum drum = music::Drum::Kick;
};

struct LoopView {
    int id, bars;
    bool recording, queued, muted;
    double progress;           // 0…1 in steps of 1/64
    std::vector<int> activity; // 32 bins
};
struct Snapshot {
    bool active = false, ready = false, recording = false, looping = false, drums = false, transitioning = false;
    int bpm = 110, groove_section = 0, transpose = 0, octave_shift = 0, octave = 4, beat = 1, loop_bars = 0;
    Meter meter = Meter::FourFour;
    Mode mode = Mode::Major;
    Groove groove = Groove::Rock;
    std::string fill_title, root_name = "C", error;
    std::map<std::size_t, std::uint8_t> pressed; // index in NoteKeys() -> sounding note
    std::vector<LoopView> loops;
    std::vector<std::uint8_t> active_notes;
    std::string Chord() const;
    std::string Status() const;
    bool CanAddLoop() const { return loops.size() < 2 || recording; }
    bool CanChangeTiming() const { return !recording && !looping; }
};

class Session {
public:
    static constexpr std::size_t kMaximumTracks = 2, kMaximumEvents = 8'192;
    static constexpr int kMaximumLoopBars = 16, kMinimumBPM = 40, kMaximumBPM = 240, kNoteVelocity = 96;
    static constexpr double kTransitionHold = 0.35, kTimerInterval = 0.003;

    // Active while the music panel has the keyboard. Turning off releases and stops everything.
    void SetActive(bool active);
    void AudioReady(double now);
    void AudioFailed(std::string_view reason);

    // True when the key belongs to the instrument, also while the sound is still loading.
    bool Key(std::string_view code, bool down, bool repeat, double now);
    void Advance(double now);
    bool NeedsTimer() const;

    void SetBPM(int bpm, double now);      // tempo and meter only without a loop or recording
    void SetMeter(Meter meter, double now);
    void SetMode(Mode mode) { state_.mode = mode; }
    void SetGroove(Groove groove) { state_.groove = rhythm_.groove = groove; }
    void SetTranspose(int semitones);      // ignored when a key would leave the MIDI range
    void SetOctaveShift(int octaves);
    void ToggleDrums(double now);
    void ToggleRecording(double now);
    void ToggleMute(int track);
    void RemoveTrack(int track);
    void Stop();                           // Escape

    Snapshot View(double now) const;
    std::vector<Event> TakeEvents();
private:
    struct Recorded {
        enum class Kind { On, Off, Drum };
        double beat;
        Kind kind;
        std::uint8_t note, velocity;
        std::uint64_t voice;
        music::Drum drum;
    };
    struct Held { std::uint8_t note; std::uint64_t voice; };
    struct Track {
        int id;
        std::vector<Recorded> events;
        double origin, length;
        std::vector<int> activity;
        bool muted = false;
        std::int64_t cycle = 0;
        std::size_t index = 0;
        std::map<std::uint64_t, Held> voices; // recorded voice -> sounding voice
    };
    double Quarter() const { return 60.0 / state_.bpm; }
    double Bar() const { return Quarter() * QuartersPerBar(state_.meter); }
    double RhythmBeat(double now) const;
    bool Shiftable(int shift) const;
    void Emit(Event::Kind kind, std::uint8_t note = 0, std::uint8_t velocity = 0, music::Drum drum = music::Drum::Kick);
    void BeginVoice(const Held& held);
    void EndVoice(const Held& held);
    void ReleasePlayback(Track& track);
    void ToggleRecordingInternal(double now);
    void StartRecordingVoices();
    void Append(Recorded event, double now);
    void FinishRecording(double now);
    void FinishAtEventLimit(double now);
    void AdvanceInternal(double now);
    void AdvancePlayback(double now);
    void AdvanceFill(double now);
    void ToggleDrumsInternal(double now);
    void ResetRhythm(double now);
    static std::vector<int> Activity(const std::vector<Recorded>& events, double length);

    Snapshot state_;
    std::vector<Event> out_;
    std::uint64_t voice_sequence_ = 0;
    std::map<std::size_t, Held> held_keys_;
    std::set<std::string, std::less<>> held_controls_;
    std::map<std::uint8_t, std::set<std::uint64_t>> voices_;
    std::set<std::uint64_t> recording_voices_;
    std::vector<Recorded> events_;
    std::vector<Track> tracks_;
    int next_track_ = 1;
    bool recording_started_ = false, space_became_transition_ = false;
    double record_origin_ = 0, rhythm_origin_ = 0, audio_ready_at_ = 0;
    DrumPerformance rhythm_;
    std::optional<double> space_down_at_;
};
} // namespace rimes::music
