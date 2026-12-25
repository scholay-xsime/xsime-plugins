// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
// Usage: music_core_tests <path of fixtures/music_mac.json, written by the Swift source>
#include "music_core.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
using namespace rimes::music;
using Json = nlohmann::json;
namespace {
void Check(bool condition, const std::string& message) { if (!condition) throw std::runtime_error(message); }
template<class T> T Named(const std::vector<T>& values, const std::string& title) {
    for (const auto value : values) if (Title(value) == title) return value;
    throw std::runtime_error("unknown title " + title);
}
const std::vector<Meter> kMeters = {Meter::ThreeFour, Meter::FourFour, Meter::SixEight};
const std::vector<Groove> kGrooves = {Groove::Rock, Groove::Funk, Groove::Shuffle, Groove::HalfTime};
const std::vector<Mode> kModes = {Mode::Major, Mode::Minor};

std::string Written(const Event& event) {
    switch (event.kind) {
    case Event::Kind::Start: return "start";
    case Event::Kind::NoteOn: return "+" + std::to_string(event.note) + "/" + std::to_string(event.velocity);
    case Event::Kind::NoteOff: return "-" + std::to_string(event.note);
    case Event::Kind::Drum: return "d" + std::to_string(DrumNote(event.drum)) + "/" + std::to_string(event.velocity);
    case Event::Kind::SilenceDrums: return "nodrums";
    case Event::Kind::Silence: return "silence";
    case Event::Kind::Stop: return "stop";
    }
    return {};
}
// Which of several loop notes starts first within one tick is random on the Mac.
std::vector<std::string> Sorted(const std::string& log) {
    std::istringstream stream(log);
    std::vector<std::string> words;
    for (std::string word; stream >> word;) words.push_back(word);
    std::sort(words.begin(), words.end());
    return words;
}
Json Written(const Snapshot& s) {
    const bool flags[] = {s.active, s.ready, s.recording, s.looping, s.drums, s.transitioning, s.CanAddLoop(), s.CanChangeTiming()};
    int bits = 0;
    for (int i = 0; i < 8; ++i) bits += flags[i] ? 1 << i : 0;
    auto pressed = Json::array(), loops = Json::array();
    for (const auto& key : s.pressed) pressed.push_back(Json::array({key.first, key.second}));
    for (const auto& loop : s.loops) {
        std::string activity;
        for (std::size_t i = 0; i < loop.activity.size(); ++i)
            if (loop.activity[i]) activity += (activity.empty() ? "" : " ") + std::to_string(i) + ":" + std::to_string(loop.activity[i]);
        loops.push_back(Json::array({loop.id, loop.bars, (loop.recording ? 1 : 0) + (loop.queued ? 2 : 0) + (loop.muted ? 4 : 0),
                                     static_cast<int>(loop.progress * 64), activity}));
    }
    return Json::array({bits, s.bpm, Title(s.meter) + Title(s.mode) + Title(s.groove), s.groove_section, s.transpose, s.octave_shift,
                        s.root_name, s.octave, s.beat, s.loop_bars, s.fill_title, s.Status(), s.Chord(), s.active_notes, pressed, loops});
}
void ReplayTrace(const Json& steps, const std::string& label) {
    Session session;
    Json last;
    bool failing = false;
    std::size_t index = 0;
    for (const auto& step : steps) {
        const auto& op = step.at(0);
        const auto kind = op.at(0).get<std::string>();
        const double now = step.at(1);
        const auto log = step.at(3).get<std::string>();
        const auto where = label + " step " + std::to_string(index++) + " " + step.dump();
        bool result = false;
        const auto number = [&] { return op.at(1).get<int>(); };
        const auto text = [&] { return op.at(1).get<std::string>(); };
        if (kind == "active") {
            session.SetActive(op.at(1).get<bool>());
            failing = step.at(4).is_array() && step.at(4).at(11).get<std::string>().find("音频启动失败") == 0;
            if (op.at(1).get<bool>()) { if (failing) session.AudioFailed("no device"); else session.AudioReady(now); }
        } else if (kind == "key") result = session.Key(text(), op.at(2).get<bool>(), op.at(3).get<bool>(), now);
        else if (kind == "advance") session.Advance(now);
        else if (kind == "bpm") session.SetBPM(number(), now);
        else if (kind == "meter") session.SetMeter(Named(kMeters, text()), now);
        else if (kind == "mode") session.SetMode(Named(kModes, text()));
        else if (kind == "groove") session.SetGroove(Named(kGrooves, text()));
        else if (kind == "transpose") session.SetTranspose(number());
        else if (kind == "octave") session.SetOctaveShift(number());
        else if (kind == "mute") session.ToggleMute(number());
        else if (kind == "remove") session.RemoveTrack(number());
        else if (kind == "drums") session.ToggleDrums(now);
        else if (kind == "record") session.ToggleRecording(now);
        else if (kind == "stop") session.Stop();
        else throw std::runtime_error("unknown step " + kind);
        std::string played;
        for (const auto& event : session.TakeEvents()) played += Written(event) + " ";
        const auto view = Written(session.View(now));
        if (step.at(4).is_array()) last = step.at(4);
        Check(result == step.at(2).get<bool>() && Sorted(played) == Sorted(log) && view == last, where + "\n  here " + played + view.dump() + "\n  Mac  " + last.dump());
    }
}
void SameHits(const std::vector<DrumHit>& hits, const Json& mac, const std::string& label) {
    Check(hits.size() == mac.size(), label);
    for (std::size_t i = 0; i < hits.size(); ++i)
        Check(std::fabs(hits[i].beat - mac[i].at(0).get<double>()) < 1e-8 && DrumNote(hits[i].drum) == mac[i].at(1).get<int>() &&
              hits[i].velocity == mac[i].at(2).get<int>(), label + " hit " + std::to_string(i));
}
void Replay(const Json& mac) {
    Check(mac.at("keys").size() == NoteKeys().size(), "key count");
    for (std::size_t i = 0; i < NoteKeys().size(); ++i)
        Check(mac["keys"][i].at(0).get<std::string>() == NoteKeys()[i].code && mac["keys"][i].at(1).get<int>() == NoteKeys()[i].note, "keyboard map");
    for (int i = 0; i < kDrumCount; ++i) Check(ChokeGroup(static_cast<Drum>(i)) == mac.at("choke").at(static_cast<std::size_t>(i)).get<int>(), "choke groups");
    for (std::size_t mode = 0; mode < 2; ++mode) for (int n = 0; n < 24; ++n)
        Check(Solfege(n + 50, 61, kModes[mode]) == mac.at("solfege").at(mode).at(static_cast<std::size_t>(n)).get<std::string>(), "solfege");
    const auto& chords = mac.at("chords");
    for (const auto& item : chords.items()) {
        std::istringstream words(item.key());
        std::string mode;
        int tonic = 0;
        std::vector<std::uint8_t> notes;
        words >> mode >> tonic;
        for (int note; words >> note;) notes.push_back(static_cast<std::uint8_t>(note));
        Check(ChordName(notes, tonic, Named(kModes, mode)) == item.value().get<std::string>(), "chord " + item.key());
    }
    for (const auto mode : kModes) for (unsigned set = 1; set < 4096; ++set) { // the fixture lists every set that has a name
        std::vector<std::uint8_t> notes;
        auto key = Title(mode) + " 60";
        for (int n = 0; n < 12; ++n) if ((set >> n) & 1U) { notes.push_back(static_cast<std::uint8_t>(48 + n)); key += " " + std::to_string(48 + n); }
        Check((ChordName(notes, 60, mode) != "—") == chords.contains(key), "chord " + key);
    }
    for (const auto& item : mac.at("grooves"))
        SameHits(GroovePattern(Named(kGrooves, item.at(1).get<std::string>()), Named(kMeters, item.at(0).get<std::string>()), item.at(2).get<int>()), item.at(3), "groove " + item.dump());
    for (const auto& item : mac.at("fills")) {
        const auto meter = Named(kMeters, item.at(0).get<std::string>());
        const int variant = item.at(1);
        Check(FillName(variant) == item.at(2).get<std::string>(), "fill name");
        SameHits(FillPattern(variant, meter, false), item.at(3), "fill " + item.dump());
        SameHits(FillPattern(variant, meter, true, variant % 4 + 1), item.at(4), "transition " + item.dump());
    }
    for (std::size_t i = 0; i < mac.at("traces").size(); ++i) ReplayTrace(mac["traces"][i], "trace " + std::to_string(i));
}
struct Stage {
    Session session;
    double now = 100;
    std::vector<Event> events;
    void Collect() { for (const auto& event : session.TakeEvents()) events.push_back(event); }
    void Key(const char* code, bool down = true) { (void)session.Key(code, down, false, now); Collect(); }
    void Tap(const char* code) { Key(code); Key(code, false); }
    void Wait(double seconds) { now += seconds; session.Advance(now); Collect(); }
    Snapshot View() const { return session.View(now); }
    bool Heard(Event::Kind kind) const { return std::any_of(events.begin(), events.end(), [&](const Event& event) { return event.kind == kind; }); }
};
void Behaviour() {
    Stage stage;
    auto& session = stage.session;
    Check(!session.Key("KeyA", true, false, 1), "an inactive instrument took a key");
    session.SetActive(true);
    Check(session.Key("KeyA", true, false, 99) && !stage.View().ready, "a key is not reserved while loading");
    session.AudioReady(stage.now);
    stage.Collect();
    Check(!stage.Heard(Event::Kind::NoteOn), "a key pressed while loading was played later");
    session.SetBPM(120, stage.now);
    stage.Key("Digit1"); stage.Key("KeyY"); stage.Key("Digit1", false); // G2 on two strings
    Check(stage.View().active_notes == std::vector<std::uint8_t>{43} && !stage.Heard(Event::Kind::NoteOff), "same pitch on two strings");
    session.SetTranspose(1);
    stage.Key("KeyY", false);
    Check(stage.View().active_notes.empty() && stage.View().root_name == "C♯", "transposing while a key is held");
    session.SetTranspose(0); session.SetOctaveShift(9);
    Check(stage.View().octave_shift == 0, "out of the MIDI range");
    session.SetOctaveShift(2'000'000'000); session.SetTranspose(-2'000'000'000);

    stage.Tap("Tab"); stage.Key("Digit1"); stage.Wait(0.6); stage.Key("Digit1", false); stage.Tap("Tab"); stage.Wait(1.4);
    Check(stage.View().active_notes == std::vector<std::uint8_t>{43} && stage.View().loop_bars == 1, "first loop");
    stage.Tap("Tab"); stage.Key("Digit5"); stage.Wait(0.2); stage.Key("Digit5", false); stage.Tap("Tab"); stage.Wait(1.8);
    Check(stage.View().active_notes == std::vector<std::uint8_t>({43, 47}) && stage.View().loops.size() == 2, "two loops");
    stage.Tap("Tab");
    Check(!stage.View().recording && !stage.View().CanAddLoop(), "third track");
    session.SetBPM(90, stage.now);
    Check(stage.View().bpm == 120, "tempo changed under a loop");
    stage.Tap("Escape");
    Check(stage.View().loops.empty() && !session.NeedsTimer() && stage.events.back().kind == Event::Kind::Silence, "Escape");

    stage.Tap("Tab");
    for (int i = 0; i < 5'000 && stage.View().recording; ++i) { stage.Tap("Digit1"); stage.now += 0.0001; }
    Check(!stage.View().recording && stage.View().looping, "event limit");
    stage.Tap("Escape");
    stage.Tap("Tab"); stage.Key("Digit4"); stage.Wait(32);
    Check(!stage.View().recording && stage.View().loop_bars == 16, "sixteen bars");
    stage.Tap("Escape");

    stage.Key("Space"); stage.Wait(0.36);
    Check(stage.View().drums && stage.View().transitioning, "Space held");
    stage.Tap("Enter");
    Check(!stage.View().drums && !stage.View().transitioning && stage.events.back().kind == Event::Kind::SilenceDrums, "drummer off");
    stage.events.clear(); stage.Wait(2);
    Check(stage.events.empty(), "a held Space started the drummer again");
    session.Advance(std::nan("")); session.Advance(1e300); (void)session.View(std::nan(""));
    Check(session.Key("Space", false, false, -1e300), "strange time");
    session.SetActive(false); stage.Collect();
    Check(stage.events.back().kind == Event::Kind::Stop && !session.Key("KeyA", true, false, stage.now), "focus lost");

    DrumPerformance drummer;
    drummer.SetEnabled(true, 0);
    drummer.RequestFill(3.4);
    Check(drummer.CurrentFill()->start == 4 && drummer.CurrentFill()->end == 8, "a late fill waits for the next bar");
    drummer.BeginTransition(4.4); drummer.ReleaseTransition(5.2);
    int kicks = 0;
    for (int step = 0; step <= 128; ++step) for (const auto& hit : drummer.Advance(step / 16.0, 0.5)) if (std::fabs(hit.beat - 8) < 1e-9 && hit.drum == Drum::Kick) ++kicks;
    Check(!drummer.CurrentFill() && drummer.Section() == 1 && kicks == 1, "back to the other section with one kick");

    KeyRouting routing;
    Check(routing.ShouldConsume("Digit1", true, false, false) && routing.ShouldConsume("Digit1", false, true, true), "owned key");
    Check(!routing.ShouldConsume("KeyN", true, true, false) && !routing.ShouldConsume("KeyN", false, false, false), "shortcut");
    Check(!routing.ShouldConsume("Digit1", true, false, true), "typing in a field");
    routing.ShouldConsume("Digit2", true, false, false); routing.Reset();
    Check(!routing.ShouldConsume("Digit2", false, false, false), "old release");
}
}
int main(int argc, char** argv) {
    try {
        std::ifstream file(argc > 1 ? argv[1] : "fixtures/music_mac.json");
        Check(file.good(), "fixture missing");
        Replay(Json::parse(file)); Behaviour();
    } catch (const std::exception& error) { std::cerr << "FAILED: " << error.what() << "\n"; return 1; }
    std::cout << "Music: keyboard, chords, patterns, Mac session traces, loops, drummer, routing passed\n";
}
