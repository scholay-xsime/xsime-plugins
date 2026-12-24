// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
#include "music_synth.hpp"
#include <algorithm>
#include <cmath>
#include <map>
namespace rimes::music {
namespace {
constexpr double kPi = 3.14159265358979323846;
double Gain(double decibels) { return std::pow(10, decibels / 20); }
double Cents(double cents) { return std::pow(2, cents / 1200); }

// SoundFont envelope of the voice, in the sampler's reading of it.
constexpr double kAttackStart = 0.000345, kAttackEnd = 0.00553, kDecayStart = 0.0062, kDecay = 0.3536, kRelease = 0.1984, kRange = 96.33, kSustain = 10.5, kEnd = 90;
constexpr double kSamplerGain = 0.610358; // full velocity, both sides together
constexpr double kFade = 0.003;           // a cut voice fades this long, so it does not click
// Filter: 9200 cents, 2400 more with velocity, 330 more at the start.
constexpr double kCutoff = 9'200, kVelocityCents = 2'400.0 / 128, kFilterSweep = 330, kSweepAttack = 0.0055, kSweepDecay = 0.4454,
                 kResonance = 1.0292, kLowestHertz = 8.1757989156;
constexpr int kFilterFrames = 16;

struct Reader { // every access is checked
    std::string_view bytes;
    std::uint32_t Number(std::size_t at, std::size_t size) const {
        if (size > bytes.size() || at > bytes.size() - size) throw KitFailure(KitError::Damaged);
        std::uint32_t value = 0;
        for (std::size_t i = size; i-- > 0;) value = (value << 8) | static_cast<unsigned char>(bytes[at + i]);
        return value;
    }
    std::uint32_t Word(std::size_t at) const { return Number(at, 2); }
    std::uint32_t Long(std::size_t at) const { return Number(at, 4); }
    std::string_view Part(std::size_t at, std::size_t size) const {
        if (at > bytes.size() || size > bytes.size() - at) throw KitFailure(KitError::Damaged);
        return bytes.substr(at, size);
    }
};
using Chunks = std::map<std::string, std::string_view, std::less<>>;
void ReadChunks(std::string_view bytes, Chunks& chunks, bool nested) {
    const Reader reader{bytes};
    for (std::size_t at = 0; at + 8 <= bytes.size();) {
        const auto id = bytes.substr(at, 4);
        const std::size_t size = reader.Long(at + 4);
        const auto body = reader.Part(at + 8, size);
        if (id == "LIST" && !nested) { if (size >= 4) ReadChunks(body.substr(4), chunks, true); }
        else chunks.emplace(std::string(id), body);
        at += 8 + size + (size & 1U);
    }
}
struct Table {
    Reader reader;
    std::size_t record, count;
    Table(const Chunks& chunks, std::string_view id, std::size_t size) : reader{{}}, record(size), count(0) {
        const auto found = chunks.find(id);
        if (found == chunks.end()) throw KitFailure(KitError::Damaged);
        reader.bytes = found->second;
        count = reader.bytes.size() / size;
        if (count < 1) throw KitFailure(KitError::Damaged);
    }
    std::uint32_t Word(std::size_t index, std::size_t offset) const { return reader.Word(index * record + offset); }
    std::uint32_t Long(std::size_t index, std::size_t offset) const { return reader.Long(index * record + offset); }
};
struct Generators { // one zone; -1 where the file says nothing
    int keys = -1, velocities = -1, root = -1, target = -1;
    std::optional<int> pan;
};
// `target` is the generator that ends a zone: 41 an instrument, 53 a sample.
std::vector<Generators> ReadZones(const Table& bags, const Table& generators, std::size_t first, std::size_t last, std::uint32_t target) {
    if (first > last || last >= bags.count || last - first > DrumKit::kMaximumZones) throw KitFailure(KitError::Damaged);
    std::vector<Generators> zones;
    Generators common;
    for (auto bag = first; bag < last; ++bag) {
        const std::size_t from = bags.Word(bag, 0), to = bags.Word(bag + 1, 0);
        if (from > to || to > generators.count || to - from > 256) throw KitFailure(KitError::Damaged);
        auto zone = common;
        for (auto i = from; i < to; ++i) {
            const auto kind = generators.Word(i, 0);
            const auto amount = static_cast<int>(generators.Word(i, 2));
            if (kind == 43) zone.keys = amount;
            else if (kind == 44) zone.velocities = amount;
            else if (kind == 17) zone.pan = amount < 0x8000 ? amount : amount - 0x10000;
            else if (kind == 58) zone.root = amount;
            else if (kind == target) zone.target = amount;
        }
        if (zone.target >= 0) zones.push_back(zone);
        else if (bag == first) common = zone; // the zone without a target holds the defaults
    }
    return zones;
}
}

std::shared_ptr<const DrumKit> DrumKit::Load(std::string_view bytes) {
    if (bytes.size() > kMaximumFile) throw KitFailure(KitError::TooLarge);
    const Reader file{bytes};
    if (file.Part(0, 4) != "RIFF" || file.Part(8, 4) != "sfbk" || file.Long(4) < 4) throw KitFailure(KitError::Damaged);
    Chunks chunks;
    ReadChunks(file.Part(12, file.Long(4) - 4), chunks, false);
    const Table presets(chunks, "phdr", 38), preset_bags(chunks, "pbag", 4), preset_generators(chunks, "pgen", 4),
        instruments(chunks, "inst", 22), instrument_bags(chunks, "ibag", 4), instrument_generators(chunks, "igen", 4), headers(chunks, "shdr", 46);
    const auto pcm = chunks.find("smpl");
    if (pcm == chunks.end()) throw KitFailure(KitError::Damaged);
    auto kit = std::make_shared<DrumKit>();
    std::size_t preset = 0;
    while (preset + 1 < presets.count && (presets.Word(preset, 20) != 0 || presets.Word(preset, 22) != 0)) ++preset; // program 0, bank 0
    if (preset + 1 >= presets.count) throw KitFailure(KitError::Damaged);
    const auto sample_count = pcm->second.size() / 2;
    for (const auto& outer : ReadZones(preset_bags, preset_generators, presets.Word(preset, 24), presets.Word(preset + 1, 24), 41)) {
        const auto instrument = static_cast<std::size_t>(outer.target);
        if (instrument + 1 >= instruments.count) throw KitFailure(KitError::Damaged);
        for (const auto& inner : ReadZones(instrument_bags, instrument_generators, instruments.Word(instrument, 20), instruments.Word(instrument + 1, 20), 53)) {
            const auto sample = static_cast<std::size_t>(inner.target);
            if (sample + 1 >= headers.count || kit->zones_.size() >= kMaximumZones) throw KitFailure(KitError::Damaged);
            Zone zone;
            const auto narrow = [](int range, int& low, int& high) {
                if (range >= 0) { low = std::max(low, range & 0xFF); high = std::min(high, range >> 8); }
            };
            narrow(outer.keys, zone.low_key, zone.high_key); narrow(inner.keys, zone.low_key, zone.high_key);
            narrow(outer.velocities, zone.low_velocity, zone.high_velocity); narrow(inner.velocities, zone.low_velocity, zone.high_velocity);
            zone.pan = std::min(500, std::max(-500, inner.pan.value_or(0) + outer.pan.value_or(0)));
            zone.start = headers.Long(sample, 20); zone.end = headers.Long(sample, 24);
            zone.rate = headers.Long(sample, 36);
            const auto original = static_cast<int>(headers.reader.Number(sample * 46 + 40, 1));
            zone.root = inner.root >= 0 && inner.root <= 127 ? inner.root : original <= 127 ? original : 60;
            if (zone.start >= zone.end || zone.end > sample_count || zone.rate < 400 || zone.rate > 192'000) throw KitFailure(KitError::Damaged);
            if (zone.low_key <= zone.high_key && zone.low_velocity <= zone.high_velocity) kit->zones_.push_back(zone);
        }
    }
    if (kit->zones_.empty()) throw KitFailure(KitError::Damaged);
    kit->samples_.resize(sample_count);
    for (std::size_t i = 0; i < sample_count; ++i) {
        const auto value = static_cast<unsigned char>(pcm->second[2 * i]) | (static_cast<unsigned char>(pcm->second[2 * i + 1]) << 8);
        kit->samples_[i] = static_cast<std::int16_t>(value < 0x8000 ? value : value - 0x10000);
    }
    return kit;
}
const DrumKit::Zone* DrumKit::Find(int key, int velocity) const {
    for (const auto& zone : zones_)
        if (key >= zone.low_key && key <= zone.high_key && velocity >= zone.low_velocity && velocity <= zone.high_velocity) return &zone;
    return nullptr;
}

const std::vector<Wave>& VoiceWaves() {
    static const std::vector<Wave> waves = [] {
        std::vector<Wave> result;
        for (int root = 24; root <= 108; root += 12) {
            const auto frequency = 440 * std::pow(2.0, (root - 69) / 12.0);
            const int cycle = std::max(8, static_cast<int>(std::round(44'100 / frequency)));
            const auto rate = std::round(frequency * cycle);
            const int harmonics = std::max(1, std::min(28, static_cast<int>(rate * 0.28 / frequency)));
            std::vector<double> wave(static_cast<std::size_t>(cycle));
            double peak = 0.001;
            for (int i = 0; i < cycle; ++i) {
                const auto phase = 2 * kPi * i / cycle;
                double value = 0;
                for (int n = 1; n <= harmonics; ++n) value += std::sin(phase * n) * (n % 2 == 0 ? 0.55 : 1.0) * std::exp(-n * 0.095) / n;
                wave[static_cast<std::size_t>(i)] = value;
                peak = std::max(peak, std::fabs(value));
            }
            std::vector<std::int16_t> samples;
            for (const auto value : wave) samples.push_back(static_cast<std::int16_t>(std::round(value / peak * 23'000)));
            result.push_back({root, rate, std::move(samples)});
        }
        return result;
    }();
    return waves;
}

// The room of the Mac (medium room): first echoes after 30 ms, half of the sound within 80 ms,
// then a tail that falls 25 dB a second.
Synth::Room::Room(double rate) {
    static constexpr double windows[][3] = {{0.0296, 0.05, 0.295}, {0.05, 0.1, 0.204}, {0.1, 0.15, 0.055}, {0.15, 0.2, 0.004}}; // from, to, energy
    static constexpr int counts[] = {8, 8, 6, 5};
    std::uint32_t seed = 0x2545F491;
    const auto random = [&] { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed / 4'294'967'296.0; };
    for (auto* taps : {&left_taps, &right_taps}) for (std::size_t w = 0; w < 4; ++w) for (int i = 0; i < counts[w]; ++i) {
        const auto time = windows[w][0] + (windows[w][1] - windows[w][0]) * (i + (w == 0 && i == 0 ? 0 : random())) / counts[w];
        taps->push_back({static_cast<std::size_t>(time * rate), std::sqrt(windows[w][2] / counts[w]) * (random() < 0.5 ? -1 : 1)});
    }
    early.assign(static_cast<std::size_t>(0.2 * rate) + 2, 0);
    late_delay = static_cast<std::size_t>(0.11 * rate);
    static constexpr double lengths[] = {0.0297, 0.0371, 0.0411, 0.0437, 0.0533, 0.0597, 0.0671, 0.0731};
    for (std::size_t i = 0; i < lines.size(); ++i) {
        lines[i].buffer.assign(static_cast<std::size_t>(lengths[i] * rate) + 1, 0);
        lines[i].gain = Gain(-21 * lengths[i]);
    }
    damping = std::exp(-2 * kPi * 9'000 / rate);
}
void Synth::Room::Clear() {
    std::fill(early.begin(), early.end(), 0.0);
    for (auto& line : lines) { std::fill(line.buffer.begin(), line.buffer.end(), 0.0); line.low = 0; }
}
void Synth::Room::Process(double input, double& left, double& right) {
    early[early_at] = input;
    const auto echo = [&](std::size_t delay) { return early[early_at >= delay ? early_at - delay : early_at + early.size() - delay]; };
    for (const auto& tap : left_taps) left += echo(tap.delay) * tap.gain;
    for (const auto& tap : right_taps) right += echo(tap.delay) * tap.gain;
    const auto feed = echo(late_delay) * 0.074;
    if (++early_at == early.size()) early_at = 0;
    std::array<double, 8> out{};
    double sum = 0;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        auto& line = lines[i];
        line.low += (line.buffer[line.at] - line.low) * (1 - damping);
        out[i] = line.low * line.gain;
        sum += out[i];
        left += i & 1U ? -out[i] : out[i];
        right += i & 2U ? -out[i] : out[i];
    }
    for (std::size_t i = 0; i < lines.size(); ++i) {
        auto& line = lines[i];
        const auto value = out[i] - sum / 4 + feed;
        line.buffer[line.at] = std::fabs(value) < 1e-15 ? 0 : value; // no denormal numbers in the tail
        if (++line.at == line.buffer.size()) line.at = 0;
    }
}

// Looks 1 ms ahead and keeps peaks at 0.9.
Synth::Limiter::Limiter(double rate) {
    delay.assign(std::max<std::size_t>(1, static_cast<std::size_t>(0.001 * rate)), {});
    release = 1 - std::exp(-1 / (0.035 * rate));
}
void Synth::Limiter::Clear() {
    std::fill(delay.begin(), delay.end(), std::array<double, 2>{});
    gain = target = 1; step = 0; hold = 0;
}
void Synth::Limiter::Process(double& left, double& right) {
    constexpr double ceiling = 0.9;
    const auto peak = std::max(std::fabs(left), std::fabs(right));
    if (peak > ceiling) {
        target = std::min(target, ceiling / peak);
        step = std::max(step, (gain - target) / static_cast<double>(delay.size()));
        hold = delay.size() + 1;
    }
    if (hold) { --hold; if (gain > target) gain = std::max(target, gain - step); }
    else { target = 1; step = 0; gain += (1 - gain) * release; }
    std::swap(left, delay[at][0]); std::swap(right, delay[at][1]);
    left *= gain; right *= gain;
    if (++at == delay.size()) at = 0;
}

Synth::Synth(double rate, std::shared_ptr<const DrumKit> kit, double room)
    : rate_(rate >= 8'000 && rate <= 384'000 ? rate : 48'000), fade_step_(1 / (kFade * rate_)), decay_(kRange / kDecay / rate_),
      release_(kRange / kRelease / rate_), dry_(std::sqrt(1 - (room >= 0 && room <= 1 ? room : kRoomMix))), wet_(std::sqrt(1 - dry_ * dry_)), kit_(std::move(kit)), room_(rate_), limiter_(rate_) {
    (void)VoiceWaves(); // made here, not in the first Render
}
bool Synth::Post(const Event& event) {
    const auto at = written_.load(std::memory_order_relaxed);
    if (at - read_.load(std::memory_order_acquire) >= kQueue) {
        if (event.kind == Event::Kind::Silence || event.kind == Event::Kind::Stop) silence_at_.store(at + 1, std::memory_order_release);
        return false;
    }
    queue_[at % kQueue] = event;
    written_.store(at + 1, std::memory_order_release);
    return true;
}
void Synth::Apply(const Event& event) {
    switch (event.kind) {
    case Event::Kind::Start: break;
    case Event::Kind::NoteOn: NoteOn(event.note, event.velocity); break;
    case Event::Kind::NoteOff: for (auto& voice : voices_) if (voice.held && voice.note == event.note) Release(voice); break;
    case Event::Kind::Drum: Strike(event.drum, event.velocity); break;
    case Event::Kind::SilenceDrums: for (auto& hit : hits_) Cut(hit); break;
    case Event::Kind::Silence: case Event::Kind::Stop:
        for (auto& voice : voices_) Cut(voice);
        for (auto& hit : hits_) Cut(hit);
        stopping_ = true;
        break;
    }
}
void Synth::Cut(Voice& voice) {
    if (!voice.wave) return;
    auto& tail = voice_tails_[next_voice_tail_];
    next_voice_tail_ = (next_voice_tail_ + 1) % kTails;
    tail = voice;
    tail.falling = true;
    voice = Voice();
}
void Synth::Cut(Hit& hit) {
    if (!hit.zone) return;
    auto& tail = hit_tails_[next_hit_tail_];
    next_hit_tail_ = (next_hit_tail_ + 1) % kTails;
    tail = hit;
    tail.falling = true;
    hit = Hit();
}
void Synth::Release(Voice& voice) { voice.held = false; }
void Synth::NoteOn(int note, int velocity) {
    if (note < 0 || note > 127 || velocity <= 0) return;
    if (stopping_) Clear(); // a new note right after Escape starts clean
    velocity = std::min(127, velocity);
    for (auto& voice : voices_) if (voice.held && voice.note == note) { Release(voice); break; }
    // A free slot, else the oldest released note, else the oldest note.
    auto& voice = *std::min_element(voices_.begin(), voices_.end(), [](const Voice& a, const Voice& b) {
        if (!a.wave != !b.wave) return !a.wave;
        if (a.held != b.held) return !a.held;
        return a.age < b.age;
    });
    Cut(voice);
    const auto& waves = VoiceWaves();
    voice.wave = &waves[static_cast<std::size_t>(std::min(7, std::max(0, (note - 18) / 12)))];
    voice.note = note;
    voice.held = true;
    voice.age = ++age_;
    voice.step = voice.wave->rate / rate_ * std::pow(2.0, (note - voice.wave->root) / 12.0);
    voice.gain = velocity * velocity / 16'129.0 * kSamplerGain * std::sqrt(0.5) * Gain(kVoiceDecibels) / 32'768;
    voice.cutoff = kCutoff + velocity * kVelocityCents;
}
void Synth::Strike(Drum drum, int velocity) {
    if (!kit_ || velocity <= 0) return;
    if (stopping_) Clear();
    velocity = std::min(127, velocity);
    if (const int group = ChokeGroup(drum)) for (auto& hit : hits_) if (hit.zone && ChokeGroup(hit.drum) == group) Cut(hit);
    auto& hit = hits_[next_hit_];
    next_hit_ = (next_hit_ + 1) % kDrumVoices;
    Cut(hit);
    const auto* zone = kit_->Find(DrumNote(drum), velocity);
    if (!zone) return;
    const auto angle = kPi / 4 * (1 + zone->pan / 500), gain = velocity * velocity / 16'129.0 * kSamplerGain * Gain(kDrumDecibels) / 32'768;
    hit.zone = zone;
    hit.drum = drum;
    hit.step = zone->rate / rate_ * std::pow(2.0, (DrumNote(drum) - zone->root) / 12.0);
    hit.left = gain * std::cos(angle);
    hit.right = gain * std::sin(angle);
}
void Synth::SetFilter(Voice& voice) const {
    const auto sweep = voice.time < kSweepAttack ? 1.0 : std::max(0.0, 1 - (voice.time - kSweepAttack) / kSweepDecay);
    const auto hertz = std::min(0.45 * rate_, kLowestHertz * Cents(voice.cutoff + kFilterSweep * sweep));
    const auto angle = 2 * kPi * hertz / rate_, alpha = std::sin(angle) / (2 * kResonance), cosine = std::cos(angle), a0 = 1 + alpha;
    voice.b0 = (1 - cosine) / 2 / a0;
    voice.b1 = (1 - cosine) / a0;
    voice.a1 = -2 * cosine / a0;
    voice.a2 = (1 - alpha) / a0;
}
double Synth::Next(Voice& voice) {
    const auto& cycle = voice.wave->cycle;
    const auto index = static_cast<std::size_t>(voice.phase);
    const auto next = index + 1 == cycle.size() ? 0 : index + 1;
    const auto part = voice.phase - static_cast<double>(index);
    const auto input = cycle[index] * (1 - part) + cycle[next] * part;
    voice.phase += voice.step;
    while (voice.phase >= static_cast<double>(cycle.size())) voice.phase -= static_cast<double>(cycle.size());
    const auto output = voice.b0 * input + voice.s1;
    voice.s1 = voice.b1 * input - voice.a1 * output + voice.s2;
    voice.s2 = voice.b0 * input - voice.a2 * output;
    // Volume: up in a line, down to the held level and away in steady decibels.
    double level = 1;
    if (voice.time < kDecayStart) level = std::min(1.0, std::max(0.0, (voice.time - kAttackStart) / (kAttackEnd - kAttackStart)));
    else if (voice.decibels < kSustain) voice.decibels = std::min(kSustain, voice.decibels + decay_);
    voice.time += 1 / rate_;
    if (!voice.held) voice.decibels += release_;
    if (voice.decibels < voice.heard || voice.decibels > voice.heard) { voice.heard = voice.decibels; voice.loudness = Gain(-voice.heard); }
    if (voice.falling) voice.fade -= fade_step_;
    const auto result = output * voice.gain * level * std::max(0.0, voice.fade) * voice.loudness;
    if (voice.decibels > kEnd || voice.fade <= 0) voice = Voice();
    return result;
}
void Synth::Next(Hit& hit, double& left, double& right) {
    const auto& samples = kit_->Samples();
    const auto length = hit.zone->end - hit.zone->start;
    const auto index = static_cast<std::size_t>(hit.position);
    if (index >= length) { hit = Hit(); return; }
    const auto at = hit.zone->start + index;
    const auto part = hit.position - static_cast<double>(index);
    const auto value = (samples[at] * (1 - part) + (index + 1 < length ? samples[at + 1] * part : 0.0)) * std::max(0.0, hit.fade);
    left += value * hit.left;
    right += value * hit.right;
    hit.position += hit.step;
    if (hit.falling && (hit.fade -= fade_step_) <= 0) hit = Hit();
}
void Synth::Clear() {
    voices_.fill(Voice()); voice_tails_.fill(Voice());
    hits_.fill(Hit()); hit_tails_.fill(Hit());
    room_.Clear(); limiter_.Clear();
    stopping_ = false;
    master_ = 1;
}
void Synth::Render(float* left, float* right, std::size_t frames) {
    if (!left || !right) return;
    const auto written = written_.load(std::memory_order_acquire);
    auto read = read_.load(std::memory_order_relaxed);
    for (; read != written; ++read) Apply(queue_[read % kQueue]);
    read_.store(read, std::memory_order_release);
    if (silence_at_.exchange(0, std::memory_order_acq_rel)) Apply({Event::Kind::Silence, 0, 0, Drum::Kick});
    for (std::size_t frame = 0; frame < frames; ++frame) {
        double melody = 0;
        const auto play = [&](Voice& voice) {
            if (!voice.wave) return;
            if (static_cast<std::int64_t>(voice.time * rate_ + 0.5) % kFilterFrames == 0) SetFilter(voice);
            melody += Next(voice);
        };
        for (auto& voice : voices_) play(voice);
        for (auto& voice : voice_tails_) play(voice);
        double room_left = 0, room_right = 0, out_left = 0, out_right = 0;
        room_.Process(melody, room_left, room_right);
        for (auto& hit : hits_) if (hit.zone) Next(hit, out_left, out_right);
        for (auto& hit : hit_tails_) if (hit.zone) Next(hit, out_left, out_right);
        out_left = (out_left + melody * dry_ + room_left * wet_) * kMasterVolume * master_;
        out_right = (out_right + melody * dry_ + room_right * wet_) * kMasterVolume * master_;
        limiter_.Process(out_left, out_right);
        left[frame] = static_cast<float>(out_left);
        right[frame] = static_cast<float>(out_right);
        if (stopping_ && (master_ -= fade_step_) <= 0) Clear();
    }
}
} // namespace rimes::music
