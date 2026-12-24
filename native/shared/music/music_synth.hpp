// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
//
// Plays the events of rimes::music::Session: the generated electronic voice and the drum kit from
// the bytes of Black_Pearl_4_LV2.sf2. Port of native/macos/BufferMusicAudio.swift; the Mac's
// AudioKit sampler, room and limiter are rebuilt here from measurements of their output.
// The caller supplies: the audio device, its sample rate, and the bytes of the kit file. Post() and
// Render() may run on two different threads (one each); Render takes no lock and allocates nothing.
#pragma once
#include "music_core.hpp"
#include <array>
#include <atomic>
#include <memory>
#include <stdexcept>

namespace rimes::music {
inline constexpr char kDrumKitFile[] = "Black_Pearl_4_LV2.sf2";
inline constexpr char kDrumKitMissing[] = "缺少 Black Pearl 架子鼓音源，请重新安装犀术IME";

enum class KitError { Damaged, TooLarge };
struct KitFailure : std::runtime_error {
    KitError code;
    explicit KitFailure(KitError value) : std::runtime_error("Invalid drum kit"), code(value) {}
};

// Reads what the kit file uses of SoundFont 2: one preset, key and velocity ranges, pan, root key
// and mono 16-bit samples played once from start to end. Loops, envelopes and tuning are not read.
class DrumKit {
public:
    static constexpr std::size_t kMaximumFile = 64 * 1024 * 1024, kMaximumZones = 4'096;
    struct Zone {
        int low_key = 0, high_key = 127, low_velocity = 0, high_velocity = 127, root = 60;
        double pan = 0;                // -500 left … 500 right
        double rate = 44'100;
        std::size_t start = 0, end = 0; // in Samples()
    };
    // Copies the samples; the bytes may be released afterwards. Throws KitFailure.
    static std::shared_ptr<const DrumKit> Load(std::string_view bytes);
    const Zone* Find(int key, int velocity) const;
    const std::vector<Zone>& Zones() const { return zones_; }
    const std::vector<std::int16_t>& Samples() const { return samples_; }
private:
    std::vector<Zone> zones_;
    std::vector<std::int16_t> samples_;
};

// One cycle of the electronic voice for each root note 24, 36 … 108.
struct Wave {
    int root;
    double rate;                       // Hz at which the samples give the root note
    std::vector<std::int16_t> cycle;
};
const std::vector<Wave>& VoiceWaves();

class Synth {
public:
    static constexpr std::size_t kVoices = 32, kDrumVoices = 16, kTails = 16, kQueue = 1'024;
    static constexpr double kMasterVolume = 0.74, kVoiceDecibels = -3, kDrumDecibels = -7, kRoomMix = 0.13;

    // Without a kit the drums stay silent. A new device rate needs a new Synth. `room` is the
    // share of echo on the electronic voice, 0…1; the drums are always dry.
    explicit Synth(double rate, std::shared_ptr<const DrumKit> kit = nullptr, double room = kRoomMix);
    // Start and Stop are for the caller's device; Stop also silences. False when more than kQueue
    // events wait (the device does not run); a Silence is never lost.
    bool Post(const Event& event);
    void Render(float* left, float* right, std::size_t frames);
private:
    struct Voice {
        const Wave* wave = nullptr;    // null: free slot
        int note = -1;
        bool held = false, falling = false;
        std::uint64_t age = 0;
        double phase = 0, step = 0, gain = 0, time = 0, decibels = 0, cutoff = 0, fade = 1, heard = 0, loudness = 1;
        double b0 = 0, b1 = 0, a1 = 0, a2 = 0, s1 = 0, s2 = 0;
    };
    struct Hit {
        const DrumKit::Zone* zone = nullptr;
        Drum drum = Drum::Kick;
        bool falling = false;
        double position = 0, step = 0, left = 0, right = 0, fade = 1;
    };
    struct Room {
        explicit Room(double rate);
        void Process(double input, double& left, double& right);
        void Clear();
        struct Tap { std::size_t delay; double gain; };
        std::vector<Tap> left_taps, right_taps;
        std::vector<double> early;
        std::size_t early_at = 0, late_delay = 0;
        struct Line { std::vector<double> buffer; std::size_t at = 0; double gain = 0, low = 0; };
        std::array<Line, 8> lines;
        double damping = 0;
    };
    struct Limiter {
        explicit Limiter(double rate);
        void Process(double& left, double& right);
        void Clear();
        std::vector<std::array<double, 2>> delay;
        std::size_t at = 0, hold = 0;
        double gain = 1, target = 1, step = 0, release = 0;
    };
    void Apply(const Event& event);
    void NoteOn(int note, int velocity);
    void Release(Voice& voice);
    void Strike(Drum drum, int velocity);
    void Cut(Voice& voice);
    void Cut(Hit& hit);
    void SetFilter(Voice& voice) const;
    double Next(Voice& voice);
    void Next(Hit& hit, double& left, double& right);
    void Clear();

    double rate_, fade_step_, decay_, release_, dry_, wet_;
    std::shared_ptr<const DrumKit> kit_;
    std::array<Voice, kVoices> voices_;
    std::array<Voice, kTails> voice_tails_;
    std::array<Hit, kDrumVoices> hits_;
    std::array<Hit, kTails> hit_tails_;
    std::size_t next_hit_ = 0, next_voice_tail_ = 0, next_hit_tail_ = 0;
    std::uint64_t age_ = 0;
    bool stopping_ = false;
    double master_ = 1;
    Room room_;
    Limiter limiter_;
    std::array<Event, kQueue> queue_{};
    std::atomic<std::size_t> written_{0}, read_{0};
    std::atomic<std::size_t> silence_at_{0}; // 1 + write position of an overflowing Silence
};
} // namespace rimes::music
