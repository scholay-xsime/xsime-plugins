// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
// Usage: morse_core_tests <path of fixtures/morse_mac.json, written by the Swift source>
#include "morse_core.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
using namespace rimes::morse;
using Json = nlohmann::json;
namespace {
void Check(bool condition, const std::string& message) { if (!condition) throw std::runtime_error(message); }
Symbols Read(const std::string& text) {
    Symbols symbols;
    for (const auto c : text) symbols.push_back(c == '-' ? Symbol::Dash : Symbol::Dot);
    return symbols;
}
std::string Name(char character) { return character ? std::string(1, character) : std::string(); }
struct Desk { // a workspace with its sounds written down
    std::string log;
    Workspace workspace{"standard", [this](Sound sound) { log += "dulrs"[static_cast<int>(sound)]; }};
};

void ReplayTrace(const Json& steps, const std::string& label) {
    Desk desk;
    auto& w = desk.workspace;
    w.SetSelected(true, 100);
    desk.log.clear();
    std::size_t index = 0;
    for (const auto& step : steps) {
        const auto where = label + " step " + std::to_string(index++) + " " + step.dump();
        const auto& op = step.at(0);
        const auto kind = op.at(0).get<std::string>();
        const double now = step.at(1);
        bool result = false;
        if (kind == "space") result = w.KeyDown(Workspace::Key::Space, 49, op.at(1).get<bool>(), false, ' ', now);
        else if (kind == "up") result = w.KeyUp(49, now);
        else if (kind == "advance") w.Advance(now);
        else if (kind == "back") result = w.KeyDown(Workspace::Key::Backspace, 51, false, false, 0x7F, now);
        else if (kind == "prepare") result = w.PrepareDelivery(now);
        else if (kind == "consume") {
            std::vector<std::uint64_t> ids;
            for (const auto& word : w.Deliverable()) if (ids.size() < op.at(1).get<std::size_t>()) ids.push_back(word.id);
            w.Consume(ids, w.Generation(), &result);
        } else if (kind == "speed") result = w.SetTiming(op.at(1).get<std::string>());
        else if (kind == "protect") w.SetProtected(op.at(1).get<bool>());
        else if (kind == "select") w.SetSelected(op.at(1).get<bool>(), now);
        else if (kind == "reset") w.Reset();
        else if (kind == "pause") w.Pause(now);
        else result = w.KeyDown(Workspace::Key::Other, op.at(1).get<std::uint32_t>(), false, op.at(3).get<bool>(),
                                static_cast<char32_t>(op.at(2).get<std::uint32_t>()), now);
        std::vector<std::string> ready;
        for (const auto& word : w.Deliverable()) ready.push_back(word.text);
        const auto tape = w.Tape(now);
        const int flags = (tape.dead_end ? 1 : 0) + (tape.pressed ? 2 : 0) + (tape.press_is_dash ? 4 : 0) +
                          (tape.last_rejected ? 8 : 0) + (w.Animating(now) ? 16 : 0);
        std::vector<double> marks = {static_cast<double>(tape.marks.size())};
        if (!tape.marks.empty()) { marks.push_back(tape.marks.back().start); marks.push_back(tape.marks.back().end.value_or(-1)); }
        const auto actual = Json::array({op, now, result, desk.log, w.OutputText(), ready, w.Incomplete(), w.Status(), w.Generation(),
            [&] { std::string text; for (const auto s : tape.pending) text += s == Symbol::Dot ? '.' : '-'; return text; }(),
            Name(tape.candidate), flags, marks, tape.letter_ticks, w.NextDeadline().has_value()});
        Check(actual == step, where + "\n  here " + actual.dump());
        desk.log.clear();
    }
}
void Replay(const Json& mac) {
    std::size_t entries = 0;
    for (int size = 1; size <= 7; ++size) for (unsigned bits = 0; bits < (1U << size); ++bits) {
        std::string text;
        for (int i = 0; i < size; ++i) text += (bits >> i) & 1U ? '-' : '.';
        const auto expected = mac.at("alphabet").value(text, std::string());
        const auto symbols = Read(text);
        Check(Name(CharacterFor(symbols)) + (HasContinuation(symbols) ? "+" : "") == expected, "alphabet " + text);
        entries += expected.empty() ? 0U : 1U;
    }
    Check(entries == mac.at("alphabet").size() && Alphabet().size() == 54, "alphabet size");
    for (std::size_t i = 0; i < mac.at("traces").size(); ++i) ReplayTrace(mac["traces"][i].at("steps"), "trace " + std::to_string(i));
    Desk desk;
    desk.workspace.SetSelected(true, 0);
    for (char32_t c = 1; c < 0xF800; ++c) {
        if (c >= 0xD800 && c < 0xE000) continue;
        bool refused = false;
        for (const auto& range : mac.at("refused")) refused = refused || (c >= range.at(0).get<std::uint32_t>() && c <= range.at(1).get<std::uint32_t>());
        Check(desk.workspace.KeyDown(Workspace::Key::Other, 1, false, false, c, 0) != refused, "typed character " + std::to_string(static_cast<unsigned long>(c)));
    }
    for (std::size_t i = 0; i < Timings().size(); ++i)
        Check(Timings()[i].title + TimingToolTip(Timings()[i]) == mac.at("tips").at(i).get<std::string>(), "speed words");
    for (const auto& tone : mac.at("tones")) {
        Sidetone voice;
        std::vector<float> all;
        const double rate = tone.at("rate");
        const auto go = [&](std::size_t frames) { const auto at = all.size(); all.resize(at + frames); voice.Render(all.data() + at, frames, rate); };
        voice.Handle(Sound::KeyDown); go(700); voice.Handle(Sound::KeyUp); go(500); voice.Handle(Sound::Letter); go(512);
        voice.Handle(Sound::KeyDown); go(1500); voice.Handle(Sound::Reject); go(3000); voice.Handle(Sound::Shutdown); go(2500);
        const auto& samples = tone.at("samples");
        for (std::size_t i = 0; i < samples.size(); ++i)
            Check(std::fabs(static_cast<double>(all.at(i * 7)) - samples[i].get<double>() * 1e-6) < 2e-6, "side tone sample " + std::to_string(i * 7));
    }
}
void Behaviour() {
    Desk desk;
    auto& w = desk.workspace;
    double now = 10;
    const auto tap = [&](const std::string& code) {
        for (const auto c : code) { w.Press(now); now += c == '.' ? 0.09 : 0.3; w.Release(now); now += 0.1; }
        now += 0.5; w.Advance(now);
    };
    Check(!w.KeyDown(Workspace::Key::Space, 49, false, false, ' ', now), "an unselected Morse took Space");
    w.SetSelected(true, now);
    tap("..."); tap("---"); tap("...");
    Check(w.OutputText() == "SOS" && w.Deliverable().empty() && w.Status() == "停顿更久即结束单词", "letters");
    now += 1.5; w.Advance(now); tap("...."); tap("..");
    Check(w.OutputText() == "SOS HI" && w.PrepareDelivery(now) && w.Deliverable().size() == 2, "words");
    const auto generation = w.Generation();
    bool drained = true;
    Check(w.Consume({w.Deliverable()[0].id}, generation, &drained) && !drained && w.OutputText() == " HI", "one word sent");
    Check(!w.Consume({w.Deliverable()[0].id}, generation), "old generation accepted");
    Check(w.Consume({w.Deliverable()[0].id}, w.Generation(), &drained) && drained && w.Words().empty(), "last word sent");
    Check(!w.EraseOne(), "Backspace with nothing left belongs to the Buffer");
    w.TakeChanges();
    w.KeyDown(Workspace::Key::Space, 7, false, false, ' ', now);
    Check(w.TakeChanges().tape && w.Tape(now + 0.5).press_is_dash && !w.Tape(now + 0.1).press_is_dash, "held key");
    w.SetSelected(false, now + 0.1);
    Check(!w.Tape(now + 0.1).pressed && !w.KeyUp(7, now + 1), "a held key survives another plug-in");
    Check(TimingFor("nonsense").id == std::string("standard") && !w.SetTiming("nonsense"), "unknown speed");
}
void Picture() {
    TapeSnapshot snapshot;
    Check(bar::MappingText(snapshot) == "·" && bar::AccessibilityText(snapshot) == "无待组合电码", "empty bar");
    snapshot.now = 12.3; snapshot.pending = Read(".-"); snapshot.candidate = 'A'; snapshot.pressed = snapshot.press_is_dash = true;
    snapshot.marks = {{10, 10.09, Symbol::Dot}, {7.9, 8.2, Symbol::Dash}, {11.8, std::nullopt, std::nullopt}};
    snapshot.letter_ticks = {11.1, 8.3};
    Check(bar::MappingText(snapshot) == "A" && bar::AccessibilityText(snapshot) == "待组合 点 划，对应 A，按键按下", "bar words");
    Check(bar::CombineWidth(snapshot.pending) == 64 && bar::CombineWidth(Read("----")) == 82, "combine slot");
    const auto tape = bar::TapePicture(snapshot);
    const auto near = [](double a, double b) { return std::fabs(a - b) < 1e-9; };
    Check(near(tape.cursor, 0.075) && tape.ticks.size() == 1 && tape.marks.size() == 3, "tape: the wiped gap hides old marks");
    Check(near(tape.marks[1].left, 0.95) && near(tape.marks[1].right, 1) && near(tape.marks[2].left, 0) && near(tape.marks[2].right, 0.075) &&
          tape.marks[2].dash && !tape.marks[0].dash, "a press across the wrap is drawn at both ends");
    snapshot.candidate = 0; snapshot.dead_end = true;
    Check(bar::MappingText(snapshot) == "?", "dead end");
    snapshot.pending.clear(); snapshot.last_rejected = true;
    Check(bar::MappingText(snapshot) == "✕", "rejected");
    snapshot.marks = {{0, 1e300, Symbol::Dot}}; snapshot.now = 1e300;
    (void)bar::TapePicture(snapshot);
}
void Tone() {
    Sidetone voice;
    std::vector<float> samples(4'800);
    voice.Render(samples.data(), samples.size(), std::numeric_limits<double>::quiet_NaN());
    voice.Render(nullptr, 10, 48'000);
    voice.Handle(Sound::KeyDown); voice.Render(samples.data(), samples.size(), 48'000);
    float peak = 0;
    for (const auto value : samples) peak = std::max(peak, std::fabs(value));
    Check(peak > 0.19F && peak <= Sidetone::kLevel + 0.001F, "tone level");
    voice.Handle(Sound::KeyUp); voice.Render(samples.data(), samples.size(), 48'000);
    Check(std::fabs(samples.back()) <= 0, "the tone goes on after the release");
}
}
int main(int argc, char** argv) {
    try {
        std::ifstream file(argc > 1 ? argv[1] : "fixtures/morse_mac.json");
        Check(file.good(), "fixture missing");
        Replay(Json::parse(file)); Behaviour(); Picture(); Tone();
    } catch (const std::exception& error) { std::cerr << "FAILED: " << error.what() << "\n"; return 1; }
    std::cout << "Morse: alphabet, Mac traces, words and delivery, input bar, side tone passed\n";
}
