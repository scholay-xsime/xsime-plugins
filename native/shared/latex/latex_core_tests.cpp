// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
// Usage: latex_core_tests fixtures/mac.json (recorded from the Swift source; see README)
#include "latex_core.hpp"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
using namespace rimes::latex;
using Json = nlohmann::json;
namespace {
void Check(bool condition, const std::string& message) { if (!condition) throw std::runtime_error(message); }
template <class T> void Same(const T& got, const T& want, const std::string& what) {
    if (got == want) return;
    std::cerr << "got:  " << Json(got).dump() << "\nwant: " << Json(want).dump() << "\n";
    throw std::runtime_error(what);
}
template <class F> void Reject(Error code, F operation, const std::string& what) {
    try { operation(); } catch (const Failure& failure) { Check(failure.code == code, what + ": " + failure.what()); return; }
    throw std::runtime_error("accepted: " + what);
}
std::string Text(const Json& value) {
    if (value.is_string()) return value.get<std::string>();
    std::string text;
    for (auto n = value.at("count").get<std::size_t>(); n; --n) text += value.at("repeat").get<std::string>();
    return text;
}
void Mac(const Json& mac) {
    const auto modes = Modes(true);
    for (std::size_t i = 0; i < modes.size(); ++i) Same(Json({ModeID(modes[i]), ModeTitle(modes[i])}), mac.at("modes").at(i), "modes");
    Same(Json(ModeID(ModeFrom("", true))), mac.at("defaultMode"), "default mode");
    Same(Json({"polisher", PluginID(Kind::Polisher), Name(Kind::Polisher)}), mac.at("kinds").at(0), "polisher");
    Same(Json({"latex", PluginID(Kind::Latex), Name(Kind::Latex)}), mac.at("kinds").at(1), "latex");
    Same(std::string(kSystemPrompt), mac.at("system").get<std::string>(), "system prompt");
    std::size_t prompts = 0;
    for (const auto& item : mac.at("checks")) {
        Input input;
        input.kind = item.at("kind") == "latex" ? Kind::Latex : Kind::Polisher;
        input.mode = ModeFrom(item.at("mode").get<std::string>(), true);
        input.text = Text(item.at("text"));
        input.images = item.at("images").get<std::size_t>();
        input.images_supported = true;
        input.reviewed = !item.at("unreviewed").get<bool>();
        input.ready = item.at("ready").get<bool>();
        input.reason = "未登录";
        const auto what = item.dump().substr(0, 300);
        Same(CanGenerate(input), item.at("can").get<bool>(), "can generate " + what);
        // With pictures in the image mode the Mac's hint is wrong; see Status.
        if (!(input.kind == Kind::Latex && input.mode == Mode::Image && input.images)) Same(Status(input), item.at("status").get<std::string>(), "status " + what);
        else if (CanGenerate(input)) Same(Status(input), std::string("可以生成"), "status with pictures");
        Same(Json({text::kSourceRole, text::TargetRole(input.kind), text::SourcePlaceholder(input.kind, input.mode), text::kWaiting}), item.at("roles"), "roles");
        Same(text::RequestDescription(input.kind, "ChatGPT"), item.at("description").get<std::string>(), "description");
        if (!item.contains("prompt")) continue;
        ++prompts;
        Same(Prompt(Instruction(input.kind, input.mode), input.text), item.at("prompt").get<std::string>(), "prompt");
        Same(input.kind == Kind::Latex && input.mode == Mode::Image ? input.images : 0, item.at("sent").get<std::size_t>(), "pictures sent");
    }
    Check(prompts > 5, "no prompts recorded");
    for (const auto& item : mac.at("answers")) {
        const auto raw = item.at("raw").get<std::string>();
        if (raw.find('\0') != raw.npos) { Reject(Error::Format, [&] { DecodeAnswer(raw); }, "NUL"); continue; } // the Mac lets it through
        std::string text, status = text::kReady;
        try { text = DecodeAnswer(raw); } catch (const Failure& failure) { status = failure.what(); }
        Same(status, item.at("status").get<std::string>(), "answer status for " + raw.substr(0, 80));
        Same(text, item.at("text").is_null() ? std::string() : item.at("text").get<std::string>(), "answer for " + raw.substr(0, 80));
    }
}
void Limits() {
    Check(Modes(false) == std::vector<Mode>{Mode::NaturalLanguage} && ModeFrom("png-latex", false) == Mode::NaturalLanguage, "image mode offered without support");
    Input input;
    input.mode = Mode::Image; input.images = 1;
    Check(!CanGenerate(input) && Status(input) == "当前连接器不支持图片", "image mode ran without support");
    input.images_supported = true;
    Check(CanGenerate(input), "one picture");
    input.images = 4;
    Check(!CanGenerate(input) && Status(input) == "一次最多 3 张图片", "four pictures");
    input = {}; input.text = "a\xFF";
    Check(!CanGenerate(input), "broken UTF-8 sent");
    const auto size = PastedImageSize(1, 3200, 100);
    Check(size && size->width == 1600 && size->height == 50, "scaled picture");
    Check(PastedImageSize(1, 5000, 1)->height == 1 && PastedImageSize(1, 20, 10)->width == 20, "small picture scaled");
    Check(!PastedImageSize(0, 1, 1) && !PastedImageSize(kPasteLimit + 1, 1, 1) && !PastedImageSize(1, 8193, 1) && !PastedImageSize(1, 0, 1) &&
              !PastedImageSize(1, 4001, 4000) && PastedImageSize(1, 4000, 4000), "picture limits");
    Check(AcceptsImage(kImageLimit) && !AcceptsImage(kImageLimit + 1) && !AcceptsImage(0), "PNG limits");
    Same(CleanAnswer({" x ", "y\n"}), std::string("x \ny"), "joined blocks");
    Reject(Error::Rejected, [] { CleanAnswer({}); }, "no blocks");
    Reject(Error::Rejected, [] { CleanAnswer({"\xE4\xBD"}); }, "broken UTF-8 in a block");
    Reject(Error::TooLarge, [] { DecodeAnswer(std::string(kWireLimit + 1, 'x')); }, "oversized answer");
    Reject(Error::Format, [] { DecodeAnswer(std::string(100000, '[')); }, "deep nesting");
    Reject(Error::Format, [] { DecodeAnswer("x\xFF"); }, "broken UTF-8");
    Reject(Error::Rejected, [] { DecodeAnswer("{\"blocks\":[{\"text\":\"a\\u0000b\"}]}"); }, "NUL in a block");
}
void Garbage() {
    std::mt19937 random(7);
    const std::string alphabet[] = {"`", "```", "\n", "{", "}", "[", "]", "\"", ":", "\"blocks\"", "\"text\"", "\\", "u00", "x", "\xE4\xBD", "\xFF", "\xE3\x80\x80", ",", " "};
    for (int i = 0; i < 20000; ++i) {
        std::string raw;
        for (auto n = random() % 20; n; --n) raw += alphabet[random() % std::size(alphabet)];
        try { (void)Json(DecodeAnswer(raw)).dump(); } catch (const Failure& failure) { (void)failure; }
    }
}
} // namespace
int main(int count, char** arguments) try {
    std::ifstream stream(count > 1 ? arguments[1] : "fixtures/mac.json", std::ios::binary);
    Check(stream.good(), "fixture not found");
    Mac(Json::parse(stream)); Limits(); Garbage();
    std::cout << "LaTeX and Polisher: Mac replay (modes, prompts, when it may run, answers), pictures, limits passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAILED: " << error.what() << "\n";
    return 1;
}
