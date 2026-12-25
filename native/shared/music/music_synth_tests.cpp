// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
// Usage: music_synth_tests <fixtures/music_sound_mac.json, recorded from the Mac's sampler> [Black_Pearl_4_LV2.sf2]
#include "music_synth.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
using namespace rimes::music;
using Json = nlohmann::json;
namespace {
void Check(bool condition, const std::string& message) { if (!condition) throw std::runtime_error(message); }
Event On(int note, int velocity = 96) { return {Event::Kind::NoteOn, static_cast<std::uint8_t>(note), static_cast<std::uint8_t>(velocity), Drum::Kick}; }
Event Off(int note) { return {Event::Kind::NoteOff, static_cast<std::uint8_t>(note), 0, Drum::Kick}; }
Event Hit(Drum drum, int velocity) { return {Event::Kind::Drum, 0, static_cast<std::uint8_t>(velocity), drum}; }
Event Plain(Event::Kind kind) { return {kind, 0, 0, Drum::Kick}; }
struct Sound {
    std::vector<float> left, right;
    double Rms(std::size_t from = 0, std::size_t to = SIZE_MAX) const {
        double sum = 0;
        to = std::min(to, left.size());
        for (auto i = from; i < to; ++i) sum += (static_cast<double>(left[i]) * left[i] + static_cast<double>(right[i]) * right[i]) / 2;
        return to > from ? std::sqrt(sum / static_cast<double>(to - from)) : 0;
    }
    double Peak() const {
        double peak = 0;
        for (const auto* side : {&left, &right}) for (const auto value : *side) { Check(std::isfinite(value), "not a number"); peak = std::max(peak, std::fabs(static_cast<double>(value))); }
        return peak;
    }
};
void Play(Synth& synth, Sound& sound, std::size_t frames, std::size_t block = 441) {
    for (const auto end = sound.left.size() + frames; sound.left.size() < end;) {
        const auto at = sound.left.size(), count = std::min(block, end - at);
        sound.left.resize(at + count); sound.right.resize(at + count);
        synth.Render(sound.left.data() + at, sound.right.data() + at, count);
    }
}
Sound Play(Synth& synth, double seconds) { Sound sound; Play(synth, sound, static_cast<std::size_t>(seconds * 44'100)); return sound; }

constexpr std::size_t kLookahead = 44; // the limiter's delay at 44.1 kHz
void Voices(const Json& mac) {
    Check(VoiceWaves().size() == mac.at("waves").size(), "waves");
    for (std::size_t i = 0; i < VoiceWaves().size(); ++i) {
        const auto& wave = VoiceWaves()[i];
        const auto& expected = mac["waves"][i];
        Check(wave.root == expected.at("root").get<int>() && std::fabs(wave.rate - expected.at("rate").get<double>()) < 0.5 &&
              wave.cycle == expected.at("cycle").get<std::vector<std::int16_t>>(), "generated wave " + std::to_string(wave.root));
    }
    const auto chain = Synth::kMasterVolume * std::pow(10, Synth::kVoiceDecibels / 20);
    for (const auto& voice : mac.at("voices")) {
        Synth synth(44'100, nullptr, 0);
        Sound sound;
        const auto frames = voice.at("frames").get<std::size_t>();
        synth.Post(On(voice.at("note").get<int>(), voice.at("velocity").get<int>()));
        if (!voice.at("release").is_null()) {
            Play(synth, sound, static_cast<std::size_t>(voice.at("release").get<double>() * 44'100));
            synth.Post(Off(voice.at("note").get<int>()));
        }
        Play(synth, sound, frames + kLookahead - sound.left.size());
        double power = 0, error = 0;
        for (const auto& sample : voice.at("samples")) {
            const auto expected = sample.at(1).get<double>() * 1e-6;
            const auto actual = static_cast<double>(sound.left.at(sample.at(0).get<std::size_t>() + kLookahead)) / chain;
            power += expected * expected; error += (actual - expected) * (actual - expected);
        }
        const auto decibels = 10 * std::log10(error / power);
        Check(decibels < -40, "voice " + std::to_string(voice.at("note").get<int>()) + " differs from the Mac by " + std::to_string(decibels) + " dB");
        std::cout << "  note " << voice.at("note") << " velocity " << voice.at("velocity") << ": difference to the Mac's sampler " << decibels << " dB\n";
    }
    // The room is another algorithm: about the same loudness while the note is held and after it,
    // not the same echoes.
    const auto& room = mac.at("room");
    Synth synth(44'100);
    Sound sound;
    synth.Post(On(room.at("note").get<int>(), room.at("velocity").get<int>()));
    Play(synth, sound, static_cast<std::size_t>(room.at("release").get<double>() * 44'100));
    synth.Post(Off(room.at("note").get<int>()));
    Play(synth, sound, 2 * 44'100);
    double held = 0, tail = 0;
    for (std::size_t i = 0; i < room.at("decibels").size(); ++i) {
        const auto level = 20 * std::log10(sound.Rms(i * 4'410 + kLookahead, (i + 1) * 4'410 + kLookahead) / chain);
        const auto expected = room["decibels"][i].get<double>();
        (i < 5 ? held : tail) += (level - expected) / (i < 5 ? 5.0 : static_cast<double>(room["decibels"].size() - 5));
    }
    Check(std::fabs(held) < 4 && std::fabs(tail) < 5, "room: " + std::to_string(held) + " dB while held, " + std::to_string(tail) + " dB after");
    std::cout << "  room: " << held << " dB while held, " << tail << " dB after\n";
}
void Behaviour() {
    Synth synth(44'100);
    Check(Play(synth, 0.1).Peak() <= 0, "noise without a note");
    for (const int note : {60, 64, 67}) synth.Post(On(note));
    const auto chord = Play(synth, 0.25);
    for (const int note : {60, 64, 67}) synth.Post(Off(note));
    Play(synth, 1.8);
    Check(chord.Rms() > 0.01 && Play(synth, 0.1).Rms() < chord.Rms() * 0.08, "chord and release");
    for (int note = 48; note < 96; ++note) synth.Post(On(note, 127));
    const auto dense = Play(synth, 0.3);
    Check(dense.Rms() > 0.05 && dense.Peak() <= 0.9001, "limiter");
    synth.Post(Plain(Event::Kind::Silence));
    Play(synth, 0.01);
    Check(Play(synth, 0.1).Peak() <= 0, "Escape leaves a sound");
    synth.Post(Hit(Drum::Kick, 127)); synth.Post(On(0)); synth.Post(On(127)); synth.Post(On(60, 0));
    Check(Play(synth, 0.1).Peak() < 1, "no kit");
    std::size_t accepted = 0;
    for (std::size_t i = 0; i < Synth::kQueue + 10; ++i) accepted += synth.Post(On(40 + static_cast<int>(i % 40))) ? 1U : 0U;
    Check(accepted == Synth::kQueue && !synth.Post(Plain(Event::Kind::Silence)), "queue limit");
    Play(synth, 0.02);
    Check(Play(synth, 0.1).Peak() <= 0, "a Silence was lost");
    synth.Render(nullptr, nullptr, 10);
    for (const double rate : {8'000.0, 48'000.0, 192'000.0, 0.0, std::nan("")}) {
        Synth other(rate);
        Sound sound;
        other.Post(On(100, 127)); Play(other, sound, 20'000);
        Check(sound.Rms() > 0.01 && sound.Peak() < 1, "device rate " + std::to_string(rate));
    }
}

// A small kit: a kick with two layers and a hat, built like the real file.
std::string Bytes(std::uint32_t value, std::size_t size) {
    std::string bytes;
    for (std::size_t i = 0; i < size; ++i) bytes += static_cast<char>(i < 4 ? (value >> (8 * i)) & 0xFFU : 0U);
    return bytes;
}
std::string Chunk(const std::string& id, const std::string& body) { return id + Bytes(static_cast<std::uint32_t>(body.size()), 4) + body + (body.size() % 2 ? std::string(1, '\0') : ""); }
std::string SmallKit() {
    const auto name = [](std::string text) { text.resize(20, '\0'); return text; };
    const auto generators = [](const std::vector<std::pair<int, int>>& values) {
        std::string bytes;
        for (const auto& value : values) bytes += Bytes(static_cast<std::uint32_t>(value.first), 2) + Bytes(static_cast<std::uint32_t>(value.second), 2);
        return bytes;
    };
    std::string pcm;
    for (std::uint32_t i = 0; i < 300; ++i) pcm += Bytes(i < 200 ? 16'384U : 49'152U, 2);
    const auto header = [&](const char* text, std::uint32_t from, std::uint32_t to) {
        return name(text) + Bytes(from, 4) + Bytes(to, 4) + Bytes(from, 4) + Bytes(from, 4) + Bytes(44'100, 4) + Bytes(60, 1) + Bytes(0, 1) + Bytes(0, 2) + Bytes(1, 2);
    };
    const std::string pdta = "pdta" +
        Chunk("phdr", name("Kit") + Bytes(0, 18) + name("EOP") + Bytes(0, 4) + Bytes(3, 2) + Bytes(0, 12)) +
        Chunk("pbag", Bytes(0, 4) + Bytes(1, 4) + Bytes(3, 4) + Bytes(5, 4)) + Chunk("pmod", Bytes(0, 10)) +
        Chunk("pgen", generators({{44, 32512}, {43, 36 | (36 << 8)}, {41, 0}, {43, 42 | (42 << 8)}, {41, 1}, {0, 0}})) +
        Chunk("inst", name("Kick") + Bytes(0, 2) + name("Hat") + Bytes(3, 2) + name("EOI") + Bytes(4, 2)) +
        Chunk("ibag", Bytes(0, 4) + Bytes(1, 4) + Bytes(3, 4) + Bytes(5, 4) + Bytes(8, 4)) + Chunk("imod", Bytes(0, 10)) +
        Chunk("igen", generators({{58, 36}, {44, 63 << 8}, {53, 0}, {44, 64 | (127 << 8)}, {53, 1}, {58, 42}, {17, 0x10000 - 500}, {53, 1}, {0, 0}})) +
        Chunk("shdr", header("soft", 0, 200) + header("hard", 200, 300) + header("EOS", 0, 0));
    return Chunk("RIFF", "sfbk" + Chunk("LIST", "INFO" + Chunk("ifil", Bytes(2, 2) + Bytes(1, 2))) + Chunk("LIST", "sdta" + Chunk("smpl", pcm)) + Chunk("LIST", pdta));
}
void SmallKits() {
    const auto bytes = SmallKit();
    const auto kit = DrumKit::Load(bytes);
    Check(kit->Zones().size() == 3 && kit->Samples().size() == 300, "small kit");
    Check(kit->Find(36, 63) == &kit->Zones()[0] && kit->Find(36, 64) == &kit->Zones()[1] && kit->Find(42, 1) && !kit->Find(37, 64), "layers");
    Synth synth(44'100, kit);
    synth.Post(Hit(Drum::ClosedHat, 127));
    const auto hat = Play(synth, 0.01);
    Check(hat.Rms() > 0.01 && std::all_of(hat.right.begin(), hat.right.end(), [](float value) { return std::fabs(value) < 1e-6F; }), "hat on the left");
    // Damaged files: refused, or something harmless. Run this under the address sanitizer.
    std::size_t refused = 0;
    const auto attempt = [&](const std::string& damaged) {
        try {
            const auto other = DrumKit::Load(damaged);
            Synth player(44'100, other);
            for (const int velocity : {1, 100}) for (const auto drum : {Drum::Kick, Drum::ClosedHat}) player.Post(Hit(drum, velocity));
            Check(Play(player, 0.01).Peak() < 1, "damaged kit");
        } catch (const KitFailure&) { ++refused; }
    };
    for (std::size_t size = 0; size < bytes.size(); ++size) attempt(bytes.substr(0, size));
    Check(refused == bytes.size(), "a cut file was accepted");
    for (std::size_t at = 0; at < bytes.size(); ++at) for (const int value : {0, 1, 0x7F, 0x80, 0xFF}) {
        if (at > 80 && at < 660 && at % 50) continue; // sample data
        auto damaged = bytes;
        damaged[at] = static_cast<char>(value);
        attempt(damaged);
    }
    Check(refused > bytes.size() + 100, "damaged tables accepted");
    try { (void)DrumKit::Load(std::string(DrumKit::kMaximumFile + 1, 'x')); Check(false, "file limit"); }
    catch (const KitFailure& failure) { Check(failure.code == KitError::TooLarge, "file limit"); }
}
void RealKit(const Json& mac, const char* path) {
    std::ifstream file(path, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const auto kit = DrumKit::Load(bytes);
    Check(kit->Zones().size() == 118, "zones");
    const auto chain = Synth::kMasterVolume * std::pow(10, Synth::kDrumDecibels / 20);
    for (const auto& hit : mac.at("drums")) {
        Synth synth(44'100, kit);
        synth.Post(Hit(static_cast<Drum>(hit.at("key").get<int>() - 36), hit.at("velocity").get<int>()));
        const auto sound = Play(synth, 0.25);
        for (const auto& sample : hit.at("samples")) {
            const auto at = sample.at(0).get<std::size_t>() + kLookahead;
            Check(std::fabs(static_cast<double>(sound.left[at]) / chain - sample.at(1).get<double>() * 1e-6) < 2e-4 &&
                  std::fabs(static_cast<double>(sound.right[at]) / chain - sample.at(2).get<double>() * 1e-6) < 2e-4, "drum " + hit.at("key").dump() + " at " + std::to_string(at));
        }
    }
    for (int drum = 0; drum < kDrumCount; ++drum) for (const int velocity : {20, 40, 65, 90, 115}) {
        Synth synth(48'000, kit);
        synth.Post(Hit(static_cast<Drum>(drum), velocity));
        const auto sound = Play(synth, 0.18);
        Check(sound.Rms() > 1e-7 && sound.Peak() < 1, "silent drum " + std::to_string(drum) + " velocity " + std::to_string(velocity));
    }
    Synth synth(44'100, kit);
    synth.Post(On(28)); synth.Post(Hit(Drum::Crash, 115)); synth.Post(Hit(Drum::OpenHat, 110)); Play(synth, 0.05);
    synth.Post(Plain(Event::Kind::SilenceDrums)); Play(synth, 0.03);
    Check(Play(synth, 0.2).Rms() > 0.001, "switching the drummer off cut the bass");
    synth.Post(Off(28)); Play(synth, 4);
    Check(Play(synth, 0.1).Rms() < 1e-5, "switched-off drums still sound");
    synth.Post(Hit(Drum::OpenHat, 110)); Play(synth, 0.05); synth.Post(Hit(Drum::CrashChoke, 1)); synth.Post(Hit(Drum::PedalHat, 1)); Play(synth, 0.05);
    Check(Play(synth, 0.05).Rms() < 0.002, "the pedal does not close the hat");
    for (int round = 0; round < 8; ++round) for (int drum = 0; drum < kDrumCount; ++drum) synth.Post(Hit(static_cast<Drum>(drum), 127));
    Check(Play(synth, 0.2).Peak() <= 0.9001, "dense drums");
    std::cout << "  real kit: 118 samples, 10 hits equal to the Mac's sampler, 26 drums at 5 velocities\n";
}
}
int main(int argc, char** argv) {
    try {
        std::ifstream file(argc > 1 ? argv[1] : "fixtures/music_sound_mac.json");
        Check(file.good(), "fixture missing");
        const auto mac = Json::parse(file);
        Voices(mac); Behaviour(); SmallKits();
        if (argc > 2) RealKit(mac, argv[2]);
    } catch (const std::exception& error) { std::cerr << "FAILED: " << error.what() << "\n"; return 1; }
    std::cout << "Music sound: voice, room, limiter, kit reader, damaged kits passed" << (argc > 2 ? "\n" : " (without the real kit)\n");
}
