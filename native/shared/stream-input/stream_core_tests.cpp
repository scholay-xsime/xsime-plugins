// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
#include "stream_core.hpp"
#include "unicode_text.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>

// The fixture holds what the Swift source answered on a Mac (README.md). Run
// from this folder, or name the fixture file as the only argument.
using namespace rimes::stream;
using Json = nlohmann::json;
using Strings = std::vector<std::string>;
namespace {
void Check(bool condition, const std::string& message) { if (!condition) throw std::runtime_error(message); }
void Same(const Json& actual, const Json& expected, const std::string& message) {
    if (actual == expected) return;
    const auto show = [](const Json& value) { return value.dump(-1, ' ', false, Json::error_handler_t::replace); };
    throw std::runtime_error(message + "\n  here: " + show(actual) + "\n  Mac:  " + show(expected));
}
template <class F> void Reject(F operation, Error code, const std::string& message) {
    try { operation(); } catch (const Failure& failure) { Check(failure.code == code, message + ": wrong reason"); return; }
    throw std::runtime_error(message);
}
template <class T> Json Maybe(const std::optional<T>& value) { return value ? Json(*value) : Json(); }
template <class T> std::optional<T> Optional(const Json& value) { return value.is_null() ? std::nullopt : std::optional<T>(value.get<T>()); }
Json List(const std::vector<Block>& blocks) {
    auto result = Json::array();
    for (const auto& block : blocks) result.push_back({block.index, block.text});
    return result;
}
std::vector<Block> Blocks(const Json& value) {
    std::vector<Block> result;
    for (const auto& block : value) result.push_back({block[0].get<int>(), block[1].get<std::string>()});
    return result;
}
template <class F> Json Outcome(F operation) {
    try { return List(operation()); }
    catch (const Failure& failure) { return {{"error", failure.code == Error::TooLarge ? "large" : "invalid"}}; }
}
std::string Payload(const std::string& prompt) { return prompt.substr(prompt.rfind('\n') + 1); }

void Rules(const Json& mac) {
    for (const auto& c : mac.at("hints"))
        Same(CompactHints(c[0].get<std::string>(), c[1].get<Offsets>(), c[2].get<std::size_t>()), c[3], "hints for " + c[0].dump());
    Same(Prompt({"fangan", {}, 5, Pace::Balanced, false, {}}), mac.at("promptFull"), "prompt text");
    for (const auto& c : mac.at("prompts"))
        Same(Payload(Prompt({c[0], c[1].get<Offsets>(), c[2], ParsePace(c[3].get<std::string>()), c[4], c[5].get<Strings>()})), c[6], "prompt payload");
    std::string flood;
    for (int count = 0; count < 4000; ++count) flood += "界";
    Same(Prompt({"fangan", {}, 5, Pace::Balanced, true, {flood, "x"}}).size(), mac.at("longExclusionBytes"), "bounded exclusions");
    for (const auto& c : mac.at("requestBodies")) Same(Json::parse(RequestBody("m", "提示/x", c[0])), c[1], "request body");
    for (const auto& c : mac.at("paste")) Same(Maybe(AppendText(c[0].get<std::string>(), c[1].get<std::string>(), c[2])), c[3], "paste " + c.dump());
    for (const auto& c : mac.at("segments"))
        Same(OutputSegments(c[0].get<std::string>(), c[1].get<std::string>(), c[2].get<Offsets>()), c[3], "segments of " + c[0].dump() + " for " + c[1].dump());
    std::string many;
    for (int count = 0; count < 450; ++count) many += "好。";
    auto sizes = Json::array();
    for (const auto& part : OutputSegments(many, "a")) sizes.push_back(unicode::Characters(part).size());
    Same(sizes, mac.at("manySegments"), "balanced groups");
    for (const auto& c : mac.at("reconcile")) {
        const auto display = Reconcile(Optional<std::string>(c[0]), c[1].get<std::string>());
        Same({display.text, Maybe(display.retained_tail)}, {c[2], c[3]}, "reconcile " + c.dump());
        Same(Maybe(SegmentTail(Optional<std::size_t>(c[4]), c[5], c[1].get<std::string>())), c[6], "segment tail " + c.dump());
    }
    for (const auto& c : mac.at("clauses")) {
        const auto split = SplitClauses(c[0].get<std::string>(), c[1].get<Offsets>());
        Same(split ? Json{split->clauses, split->separators} : Json(), c[2], "clauses of " + c[0].dump());
    }
    for (const auto& c : mac.at("combine")) Same(Combine(c[0].get<std::vector<Strings>>(), c[1].get<Strings>(), c[2]), c[3], "combine " + c.dump());
    for (const auto& c : mac.at("usable")) Same(Maybe(UsableCandidate(c[0].get<std::string>())), c[1], "usable " + c.dump());
    for (const auto& c : mac.at("characters")) {
        const auto text = c[0].get<std::string>();
        Same(unicode::Characters(text), c[1], "characters");
        Same(Utf16Length(text), c[2], "UTF-16 length");
    }
    for (const auto& c : mac.at("answers")) {
        const auto text = c[0].get<std::string>();
        Same(Outcome([&] { return DecodeReadings(text, c[1]); }), c[2], "answer " + c.dump());
        Same(List(PartialReadings(text, c[1])), c[3], "partial answer " + c.dump());
    }
    for (const auto& c : mac.at("merge")) Same(Outcome([&] { return MergeRetry(Blocks(c[0]), Blocks(c[1]), c[2]); }), c[3], "merge " + c.dump());
    for (const auto& c : mac.at("routes")) {
        KeyContext key;
        key.key = Optional<std::int32_t>(c[0]);
        key.modifiers = c[1];
        key.buffer_enabled = c[2]; key.plugin_selected = c[3]; key.secure_input = c[4]; key.trusted_focus = c[5]; key.composing = c[6];
        Same({static_cast<int>(RouteKey(key)), NavigationDirection(key.key, key.modifiers)}, {c[7], c[8]}, "key route " + c.dump());
    }
}

// What the fixture's stand-in for Rime answers.
std::optional<Strings> Rime(const std::string& clause, std::size_t maximum) {
    const auto n = std::to_string(clause.size());
    if (clause.size() % 5 == 0) return std::nullopt;
    if (clause.size() % 5 == 1) return Strings{"你好ab", ""};
    Strings all{"读" + n, " 读" + n + " ", "另读" + n, "x", "三读" + n};
    all.resize(std::min(all.size(), maximum));
    return all;
}
class Replay {
public:
    explicit Replay(bool local) {
        settings_.local_first = settings_.local_ready = local;
        settings_.engine_name = "测试引擎";
        settings_.delivery_key = "⏎";
        session_ = Session(settings_);
    }
    void Run(const Json& entries, const std::string& name) {
        Json state;
        std::size_t position = 0;
        for (const auto& entry : entries) {
            const auto where = name + " step " + std::to_string(position++) + " " + entry[0].dump();
            log_ = Json::array();
            const auto generation = session_.Generation();
            changed_ = false;
            const int handled = Apply(entry[0]) ? 1 : 0;
            Same(handled + (session_.Generation() == generation ? 0 : 2), entry[1], where + ": handled, and delivery revoked");
            Same(log_, entry.size() > 2 ? entry[2] : Json::array(), where + ": requests");
            if (entry.size() > 3) {
                auto shown = entry[3];
                shown.back() = state.is_null() ? Json() : state.back(); // a deadline alone is nothing to redraw
                Check(changed_ || shown == state || position == 1, where + ": change not reported");
                state = entry[3];
            }
            Same(State(), state, where + ": state");
        }
    }
private:
    bool Take(Step step) {
        const bool handled = step.handled;
        changed_ = changed_ || step.changed;
        while (!step.actions.empty()) {
            std::vector<Action> later;
            for (const auto& action : step.actions) {
                if (action.kind == Action::Kind::Cancel) {
                    if (const auto asked = std::find(asked_.begin(), asked_.end(), action.request); asked != asked_.end())
                        log_.push_back({"cancel", asked - asked_.begin() + 1});
                } else if (action.kind == Action::Kind::StartAI) {
                    asked_.push_back(action.request);
                    log_.push_back({"ask", asked_.size(), action.maximum, Payload(action.prompt)});
                } else {
                    std::vector<Strings> candidates;
                    for (const auto& clause : action.clauses.clauses)
                        if (auto found = Rime(clause, action.maximum)) candidates.push_back(*found); else break;
                    auto answered = candidates.size() == action.clauses.clauses.size() ? session_.LocalCandidates(action.request, candidates, now_)
                                                                                       : session_.LocalFailed(action.request, now_);
                    Check(answered.handled, "local answer refused");
                    changed_ = changed_ || answered.changed;
                    later.insert(later.end(), answered.actions.begin(), answered.actions.end());
                }
            }
            step.actions = std::move(later);
        }
        return handled;
    }
    bool Apply(const Json& op) {
        const auto name = op[0].get<std::string>();
        const auto request = [&] { return asked_.at(op[1].get<std::size_t>() - 1); };
        if (name == "type") return Take(session_.Type(op[1].get<std::string>()[0], now_));
        if (name == "insert") return Take(session_.Insert(op[1].get<std::string>(), now_));
        if (name == "space") return Take(session_.Space(now_));
        if (name == "comma") return Take(session_.Comma(now_));
        if (name == "backspace") return Take(session_.Backspace(now_));
        if (name == "selectAll") return Take(session_.SelectAll());
        if (name == "move") return Take(session_.Move(op[1]));
        if (name == "return") return Take(session_.Return(now_));
        if (name == "refresh") return Take(session_.Refresh(now_));
        if (name == "invalidate") return Take(session_.Invalidate());
        if (name == "prepare") return Take(session_.PrepareDelivery());
        if (name == "configure") {
            settings_.candidates = op[1];
            settings_.pace = ParsePace(op[2].get<std::string>());
            settings_.ai_unavailable = op[3].get<bool>() ? std::optional<std::string>("请先登录") : std::nullopt;
            return Take(session_.Configure(settings_, now_));
        }
        if (name == "tick") {
            const auto end = op[1].get<Time>();
            while (session_.NextDeadline() && *session_.NextDeadline() <= end) {
                now_ = std::max(now_, *session_.NextDeadline());
                Take(session_.Tick(now_));
            }
            now_ = end;
            return true;
        }
        // Late answers are the point of the trace; the Mac drops them silently.
        if (name == "reading") Take(session_.AIReading(request(), {op[2], op[3]}, now_));
        else if (name == "activity") Take(session_.AIActivity(request(), op[2].get<std::string>()));
        else if (name == "finished") Take(session_.AIFinished(request(), Blocks(op[2]), now_));
        else if (name == "failed") {
            const auto kind = op[2].get<std::string>();
            const auto error = kind == "cancelled" ? Error::Cancelled : kind == "timeout" ? Error::TimedOut : kind == "failed" ? Error::Failed : Error::Unavailable;
            Take(session_.AIFailed(request(), error, kind == "unavailable" ? "额度用完" : "", now_));
        } else if (name == "deliver") {
            const auto pending = session_.Deliverable();
            const auto generation = session_.Generation() + (op[2].get<bool>() ? 1 : 0);
            Same(session_.DeliverySegment(pending.at(0).id, generation).has_value(), op[3], "delivery permission");
            std::vector<std::uint64_t> ids;
            for (std::size_t index = 0; index < op[1].get<std::size_t>(); ++index) ids.push_back(pending.at(index).id);
            auto step = session_.Delivered(ids, generation);
            Same(step.drained, op[4], "drained");
            return Take(std::move(step));
        } else throw std::runtime_error("unknown step " + name);
        return true;
    }
    Json State() {
        const auto view = session_.View();
        const auto number = [&](std::uint64_t id) { return names_.emplace(id, names_.size() + 1).first->second; };
        auto rows = Json::array(), pending = Json::array();
        for (const auto& row : view.rows) {
            auto chips = Json::array();
            for (const auto& chip : row) chips.push_back({number(chip.id), chip.text, chip.ordinal, chip.selected, Maybe(chip.retained_tail)});
            rows.push_back(chips);
        }
        for (const auto& segment : session_.Deliverable()) pending.push_back(number(segment.id));
        return {static_cast<int>(view.phase), view.message, view.status, view.source, view.source_selected, rows, pending,
                session_.Incomplete(), session_.CanNavigate(), Maybe(session_.NextDeadline())};
    }
    Settings settings_;
    Session session_;
    Time now_ = 0;
    bool changed_ = false;
    Json log_;
    std::vector<std::uint64_t> asked_;
    std::map<std::uint64_t, std::size_t> names_;
};

void Limits() {
    Reject([] { Prompt({"\xff", {}, 5, Pace::Balanced, false, {}}); }, Error::InvalidConfiguration, "broken raw line reached the AI");
    Reject([] { DecodeReadings(std::string(kMaximumAnswerBytes + 1, ' '), 5); }, Error::TooLarge, "oversized answer accepted");
    Reject([] { DecodeReadings(std::string(100000, '['), 5); }, Error::InvalidResult, "deep answer accepted");
    Reject([] { DecodeReadings(R"({"blocks":[{"text":"a\u0000b"}]})", 5); }, Error::InvalidResult, "NUL accepted");
    Reject([] { ValidateReadings({{0, "好\xE5\xA5"}}, 5); }, Error::InvalidResult, "broken UTF-8 accepted");
    Check(PartialReadings("{\"blocks\":[{\"text\":\"好\xE5\xA5", 5) == std::vector<Block>{{0, "好"}}, "split character shown");
    Check(PartialReadings(R"({"blocks":[{"text":"好\)", 5) == std::vector<Block>{{0, "好"}}, "split escape shown");
    Check(!AppendText("\xC0\xAF", "", 100) && !AppendText("\xED\xA0\x80", "", 100) && !AppendText("a", "", 0), "broken paste accepted");
    Check(CompactHints(std::string(513, 'a')).empty() && !LocalClauses(std::string(513, 'a')), "long line analysed");
    Check(!LocalClauses("a b c d e f g h i") && LocalClauses("a b c d e f g h"), "clause limit");
    Check(RefreshDeadline(10500, 10000) == 10720 && RefreshDeadline(10750, 10000) == 10800, "refresh policy");
    Check(ByteOffset("a😀好", 3) == 5 && ByteOffset("a", 9) == 1, "byte offset");
    Reject([] { LocalReadings({{"ni", "hao"}, {""}}, {{"你"}}, {}, 5); }, Error::InvalidResult, "missing clause accepted");

    Settings settings;
    settings.engine_name = "测试";
    Session session(settings);
    Check(!session.Type(' ', 0).handled && !session.Type(',', 0).handled && !session.Type('\x7f', 0).handled, "wrong key taken");
    Check(session.Insert(std::string(kMaximumRawBytes, 'a'), 0).actions.size() == 1, "full line refused");
    Check(session.Type('b', 0).handled && session.View().phase == Phase::Failed && session.Raw().size() == kMaximumRawBytes, "line limit");
    session.Insert("b", 0);
    Check(session.View().status == "输入内容超过 16 KB", "limit message");
    session.Insert(std::string("\0", 1), 0);
    Check(session.View().status == "这段内容无法作为意识流输入", "unusable text message");
    Check(session.Invalidate().changed && session.Raw().empty() && !session.NextDeadline(), "invalidate");

    // Never more than two requests: later text waits and is asked as a whole.
    const auto one = session.Insert("ni", 0).actions, two = session.Insert("hao", 0).actions;
    Check(one.size() == 1 && two.size() == 1 && session.Insert("ma", 0).actions.empty(), "third request started");
    const auto next = session.AIReading(two[0].request, {0, "你好"}, 0).actions;
    Check(next.size() == 2 && next[0].kind == Action::Kind::Cancel && next[0].request == one[0].request &&
              next[1].kind == Action::Kind::StartAI && next[1].prompt.find("\"rawInput\":\"nihaoma\"") != std::string::npos,
          "waiting text not asked");
    session.AIFinished(next[1].request, {{0, "你好吗"}, {1, "你好嘛"}}, 0);
    const auto generation = session.Generation();
    Check(session.Move(1).handled && session.Generation() != generation, "delivery survived another choice");
    const auto moved = session.Generation();
    Check(session.Move(1).handled && session.Generation() == moved, "end of the list moved");
    Check(!session.Return(0).handled && session.Deliverable().at(0).text == "你好嘛" && session.View().rows.size() == 1, "choice not confirmed");
    session.Invalidate();

    // Real Rime needs time: whatever was typed meanwhile wins over its answer.
    settings.local_first = settings.local_ready = true;
    session.Configure(settings, 0);
    const auto first = session.Insert("nihao", 0).actions;
    Check(first.size() == 1 && first[0].kind == Action::Kind::StartLocal && first[0].clauses.clauses == Strings{"nihao"}, "local start");
    Check(!session.AIReading(first[0].request, {0, "你好"}, 0).handled, "AI answered a local request");
    session.Type('a', 1);
    session.LocalCandidates(first[0].request, {{"你好"}}, 2);
    Check(session.Deliverable().empty() && session.View().rows.size() == 1 && session.Incomplete(), "old answer may be delivered");
    Check(session.Tick(220).actions.empty(), "asked too early");
    const auto second = session.Tick(221).actions;
    Check(second.size() == 1 && second[0].kind == Action::Kind::StartLocal, "second local start");
    const auto declined = session.LocalCandidates(second[0].request, {{"你好a"}}, 230).actions;
    Check(declined.size() == 1 && declined[0].kind == Action::Kind::StartAI && declined[0].request == second[0].request, "AI not asked");
    Check(!session.LocalFailed(second[0].request, 231).handled, "Rime answered twice");
    session.AIFinished(second[0].request, {{0, "你好啊"}, {1, "拟好啊"}}, 240);
    Check(session.View().phase == Phase::Ready && session.Deliverable().size() == 1, "AI answer lost");
    session.Invalidate();
    Check(!session.AIFinished(second[0].request, {{0, "迟到"}}, 250).handled && session.View().rows.empty(), "late answer shown");
}
} // namespace

int main(int count, char** arguments) {
    try {
        std::ifstream file(count > 1 ? arguments[1] : "fixtures/mac.json", std::ios::binary);
        Check(file.good(), "fixture missing");
        const auto mac = Json::parse(file);
        Rules(mac);
        std::size_t steps = 0, traces = 0;
        for (const auto& trace : mac.at("traces")) {
            Replay(trace[0]).Run(trace[1], "trace " + std::to_string(traces++));
            steps += trace[1].size();
        }
        Limits();
        std::cout << "Stream input: rules and " << steps << " session steps equal to the Mac; limits and malformed input passed\n";
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << "\n";
        return 1;
    }
}
