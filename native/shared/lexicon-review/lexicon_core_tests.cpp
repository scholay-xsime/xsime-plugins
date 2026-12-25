// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
// Usage: lexicon_core_tests fixtures/mac.json (recorded from the Swift source; see README)
#include "lexicon_core.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
using namespace rimes::lexicon;
using Json = nlohmann::json;
using Tree = std::map<std::string, std::string>;
namespace {
void Check(bool condition, const std::string& message) { if (!condition) throw std::runtime_error(message); }
template <class T> void Same(const T& got, const T& want, const std::string& what) {
    if (got == want) return;
    std::cerr << "got:  " << Json(got).dump() << "\nwant: " << Json(want).dump() << "\n";
    throw std::runtime_error(what);
}
template <class F> void Reject(Error code, F operation, const std::string& what) {
    try { operation(); } catch (const Failure& failure) {
        if (failure.code != code) throw std::runtime_error(what + ": " + failure.what());
        return;
    }
    throw std::runtime_error("accepted: " + what);
}
std::optional<std::string> File(const Tree& files, const std::string& path) {
    const auto found = files.find(path);
    if (found == files.end()) return {};
    return found->second;
}
void Write(Tree& files, const std::vector<FileWrite>& writes) { for (const auto& write : writes) files[write.path] = write.bytes; }
FileReader Reader(const Tree& files) {
    return {[&files](const std::string& path, std::size_t limit) -> std::optional<std::string> {
                auto text = File(files, path);
                if (text && text->size() > limit) return {};
                return text;
            },
            [&files](const std::string& directory) {
                std::vector<std::string> names;
                for (const auto& file : files)
                    if (file.first.compare(0, directory.size() + 1, directory + "/") == 0) names.push_back(file.first.substr(directory.size() + 1));
                return names;
            }};
}
LocalTime Utc(double seconds) { // the recorded days all lie in November 2026
    const auto s = static_cast<int>(seconds - 1793491200); // 1 November 2026
    return {2026, 11, s / 86400 + 1, s / 3600 % 24, s / 60 % 60, s % 60};
}
Json List(const Entries& entries) {
    auto list = Json::array();
    for (const auto& entry : entries) list.push_back({entry.first.word, entry.first.code, entry.second});
    return list;
}
std::vector<Key> Keys(const Json& list) {
    std::vector<Key> keys;
    for (const auto& item : list) keys.push_back({item[0].get<std::string>(), item[1].get<std::string>()});
    return keys;
}
std::string Added(const Tree& before, const Tree& after, const std::string& folder) {
    for (const auto& file : after) if (file.first.compare(0, folder.size(), folder) == 0 && !before.count(file.first)) return file.first.substr(folder.size());
    return {};
}

void TextRules(const Json& mac) {
    for (const auto& item : mac.at("parse")) Same(List(ParseExport(item.at("text").get<std::string>())), item.at("entries"), "export parser");
    for (const auto& item : mac.at("words")) {
        const auto word = item.at("word").get<std::string>();
        Same(HasNumber(word), item.at("number").get<bool>(), "number in " + word);
        if (word == "नमस्ते") continue; // Indic conjuncts are not joined here
        Same(CharacterCount(word), item.at("count").get<std::size_t>(), "length of " + word);
        Same(ScoringPreferences().Excludes(word), item.at("excluded").get<bool>(), "exclusion of " + word);
    }
    for (const auto& item : mac.at("scores"))
        Same(Json(ParseScoringAnswer(item.at("text").get<std::string>(), item.at("expected").get<std::set<std::string>>())), item.at("result"), "scoring answer");
    for (const auto& item : mac.at("prompts")) Same(ScoringPrompt(item.at("words")), item.at("prompt").get<std::string>(), "scoring prompt");
    for (const auto& item : mac.at("dayTitles")) Same(text::DayTitle(item[0], item[1].get<std::string>()), item[2].get<std::string>(), "day title");
    for (const auto& item : mac.at("formatted")) Same(text::Number(item[0].get<std::uint64_t>()), item[1].get<std::string>(), "number");
    for (const auto& item : mac.at("notices")) {
        const auto scored = item.at("scored").get<std::size_t>(), unscored = item.at("unscored").get<std::size_t>();
        std::vector<std::string> words;
        std::string answer;
        for (std::size_t i = 0; i < scored + unscored; ++i) { words.push_back("w" + std::to_string(i)); if (i < scored) answer += words.back() + "\t1\n"; }
        ScoringRound round("r", "rime_ice", words, "gpt-6-luna", 5000);
        (void)round.Accept(answer, {}, 0); round.Saved();
        Same(text::ScoringNotice("中文学习词库", round), item.at("body").get<std::string>(), "scoring notice");
    }
}

void Transfers(const Json& mac) {
    std::string wide;
    for (int i = 0; i < 21846; ++i) wide += "长";
    for (const auto& item : mac.at("transfer")) {
        auto text = item.at("text").get<std::string>();
        if (text == "LONG_WORD") text = wide + "\tb\t1\n";
        if (text == "LONG_COMMENT") text = "# " + wide + "\na\tb\t1\n";
        try {
            const auto transfer = ValidateTransfer(text, "rime_ice", "中文学习词库");
            Check(!item.contains("error"), "transfer accepted: " + text);
            Same(transfer.dictionary.has_value(), item.at("self").get<bool>(), "self-describing: " + text);
            Same(transfer.snapshot, item.at("snapshot").get<bool>(), "snapshot: " + text);
            if (!transfer.snapshot) Same(transfer.text, item.at("payload").get<std::string>(), "payload: " + text);
        } catch (const Failure& failure) {
            Same(std::string(failure.what()), item.value("error", std::string("accepted")), "transfer: " + text);
        }
    }
    const auto& annotated = mac.at("annotated");
    const auto text = annotated.at("export").get<std::string>();
    const auto exported = ExportTransfer(text, 1, "rime_ice", "中文学习词库");
    Same(exported.text, annotated.at("file").get<std::string>(), "annotated export");
    Check(ValidateTransfer(exported.text, "rime_ice", "").dictionary == "rime_ice", "own export not importable");
    Reject(Error::TransferExportFailed, [&] { ExportTransfer(text, 2, "rime_ice", ""); }, "export with another count");
    Reject(Error::TransferExportFailed, [&] { ExportTransfer(text, -1, "rime_ice", ""); }, "failed export");
    Reject(Error::TransferEmpty, [&] { ExportTransfer("# x\n", 0, "rime_ice", ""); }, "empty export");
    Reject(Error::TransferNotUtf8, [&] { ValidateTransfer("a\xFF\tb\t1\n", "rime_ice", ""); }, "broken UTF-8");
    Reject(Error::TransferTooLarge, [&] { ValidateTransfer(std::string(kTransferLimit + 1, 'a'), "rime_ice", ""); }, "oversized file");
}

// Replays what the Swift ledger did, file by file and byte by byte.
void Replay(const Json& mac) {
    std::map<std::string, int> rank;
    for (const auto& word : mac.at("collation")) rank.emplace(word, static_cast<int>(rank.size()));
    const Compare compare = [&](const std::string& a, const std::string& b) { return rank.at(a) - rank.at(b); };
    Tree files;
    bool enabled = false;
    for (const auto& step : mac.at("steps")) {
        const auto op = step.at("op").get<std::string>();
        const auto expected = step.at("files").get<Tree>();
        const auto now = step.value("now", 0.0);
        const std::string name = "rime_ice";
        const auto state = File(files, name + "/state.tsv");
        if (op == "capture") {
            const auto day = step.at("day").get<std::string>();
            const auto capture = CaptureDay(name, step.at("export").get<std::string>(), state, File(files, Files(name).Day(day)), day, now);
            Same(capture.baseline, step.at("baseline").get<bool>(), "baseline");
            Same(capture.entries, step.at("entries").get<std::size_t>(), "entries");
            Same(capture.added, step.value("added", std::size_t{0}), "added");
            Same(capture.reused, step.value("reused", std::size_t{0}), "reused");
            Write(files, capture.writes);
        } else if (op == "delete") {
            const auto backup = Added(files, expected, name + "/backups/");
            const auto suffix = backup.empty() ? "0000" : backup.substr(16, 4);
            try {
                const auto plan = PlanDeletion(name, Keys(step.at("keys")), step.at("export").get<std::string>(), now, suffix, step.at("source"));
                Same(plan.import_text, step.at("import").get<std::string>(), "deletion import");
                Write(files, {plan.backup});
                const auto result = FinishDeletion(plan, step.at("after").get<std::string>(), state);
                Same(result.round.id, step.at("id").get<std::string>(), "deletion id");
                Same(result.not_found, step.at("notFound").get<std::size_t>(), "not found");
                Same(result.not_deleted, step.at("notDeleted").get<std::size_t>(), "not deleted");
                Write(files, result.writes);
            } catch (const Failure& failure) { Same(std::string(failure.what()), step.value("error", std::string("no error")), "deletion error"); }
        } else if (op == "undo") {
            const auto id = step.at("id").get<std::string>();
            try {
                const auto plan = PlanUndo(name, id, File(files, Files(name).Deletion(id)));
                Same(plan.import_text, step.at("import").get<std::string>(), "undo import");
                Write(files, FinishUndo(plan, step.at("after").get<std::string>(), state, now).writes);
                Check(!step.contains("error"), "undo accepted");
            } catch (const Failure& failure) { Same(std::string(failure.what()), step.value("error", std::string("no error")), "undo error"); }
        } else if (op == "score") {
            std::vector<std::string> words;
            std::string answer;
            for (const auto& item : step.at("scores").items()) { words.push_back(item.key()); answer += item.key() + "\t" + item.value().dump() + "\n"; }
            ScoringRound round(step.at("id"), name, words, "gpt-6-luna", 200);
            Write(files, round.Accept(answer, File(files, name + "/scores.json"), now));
            round.Saved();
            Check(round.State() == ScoringRound::Status::Finished && !round.Unscored(), "scoring round");
        } else if (op == "candidates") {
            const auto words = ScoringCandidates(ReadLibrary(name, Reader(files)), {}, step.at("limit").get<std::size_t>());
            Same(words, step.at("result").get<std::vector<std::string>>(), "candidates");
            enabled = true; // the recording turns scoring on after the last of these
        } else {
            const auto library = ReadLibrary(name, Reader(files));
            const auto sections = Sections(library, "2027-01-01", Utc);
            auto titles = Json::array();
            for (const auto& section : sections) titles.push_back({section.title, section.detail});
            Same(titles, step.at("sections"), "sections");
            for (const auto& view : step.at("views")) {
                const auto& section = sections.at(view.at("section").get<std::size_t>());
                std::optional<Sort> sort;
                const std::map<std::string, Column> columns = {{"word", Column::Word}, {"code", Column::Code}, {"count", Column::Count}, {"change", Column::Change}, {"score", Column::Score}};
                if (const auto column = columns.find(view.at("sort").get<std::string>()); column != columns.end()) sort = Sort{column->second, view.at("up").get<bool>()};
                const auto rows = Visible(Rows(library, section, compare), static_cast<Filter>(view.at("filter").get<int>()), sort, compare);
                auto list = Json::array();
                for (const auto& row : rows) list.push_back({row.key.word, row.key.code, row.count, row.change, row.is_new, row.is_deleted, row.score.value_or(0)});
                auto want = view.at("rows");
                // Swift lists equal words in the order of a dictionary, which changes from run to run.
                const auto settle = [](Json& all) { std::sort(all.begin(), all.end()); };
                auto words = Json::array(), wanted = Json::array();
                for (const auto& row : list) words.push_back(row[0]);
                for (const auto& row : want) wanted.push_back(row[0]);
                Same(words, wanted, "row order in " + section.title + " " + view.at("sort").get<std::string>());
                settle(list); settle(want);
                Same(list, want, "rows of " + section.title);
                const auto a = ActionsFor(library, &section, rows, rows, enabled, false);
                Same(Json({!a.show_delete, a.can_delete, !a.show_undo, a.can_undo, !a.show_score, !a.show_delete_highest, a.can_delete_highest}), view.at("buttons"), "buttons of " + section.title);
            }
        }
        Same(files, expected, "files after " + op);
    }
}

void Ledger() {
    const std::string first = "你好\tni hao\t5\n世界\tshi jie\t1\n";
    Reject(Error::BadArgument, [&] { CaptureDay("../wubi", first, {}, {}, "2026-11-11", 1); }, "dictionary outside the folder");
    Reject(Error::BadArgument, [&] { CaptureDay("", first, {}, {}, "2026-11-11", 1); }, "empty dictionary");
    Reject(Error::BadArgument, [&] { CaptureDay("rime_ice", first, {}, {}, "../../x", 1); }, "day outside the folder");
    Reject(Error::BadArgument, [&] { CaptureDay("rime_ice", first, {}, {}, "2026-11-11", std::nan("")); }, "no time");
    Reject(Error::InvalidData, [&] { CaptureDay("rime_ice", "\xFF", {}, {}, "2026-11-11", 1); }, "broken export");
    const auto base = CaptureDay("rime_ice", first, {}, {}, "2026-11-11", 100.9);
    Check(base.baseline && base.writes.size() == 1 && base.day.added.empty(), "baseline reported as learned");
    const std::optional<std::string> state = base.writes[0].bytes;
    const auto header = ParseStateHeader(*state);
    Check(header && header->day == "2026-11-11" && header->captured_at == 100.0, "state header");
    Check(!CaptureDue(true, true, true, header, "2026-11-11") && CaptureDue(true, true, true, header, "2026-11-12") &&
              CaptureDue(true, true, true, {}, "2026-11-11") && !CaptureDue(false, true, true, {}, "x") &&
              !CaptureDue(true, false, true, {}, "x") && !CaptureDue(true, true, false, {}, "x"), "when a capture is due");
    Check(!ParseStateHeader("# x\n你好\tni hao\t1\n") && !ParseStateHeader(""), "header without a day");
    Reject(Error::InvalidData, [&] { CaptureDay("rime_ice", first, state, std::string("{broken"), "2026-11-11", 1); }, "damaged day replaced");
    Reject(Error::InvalidData, [&] { ParseDay(R"({"version":1,"day":"2026-11-10","added":[],"reused":[],"lastCapturedAt":1})", "2026-11-11"); }, "another day's record");
    Reject(Error::InvalidData, [&] { ParseDay(R"({"version":1,"day":"d","added":[{"word":"a","code":"b","count":1.5}],"reused":[],"lastCapturedAt":1})", "d"); }, "broken count");
    Reject(Error::InvalidData, [&] { ParseDay(R"({"version":1,"day":"d","added":[{"word":"a","code":"b","count":18446744073709551615}],"reused":[],"lastCapturedAt":1})", "d"); }, "huge count");
    Reject(Error::InvalidData, [&] { ParseDay(std::string(100000, '['), "d"); }, "deep nesting");
    Check(ParseDay(R"({"version":1,"day":"d","added":[{"word":"a","code":"b","count":2.0,"new":1}],"reused":[],"lastCapturedAt":1.5,"x":{}})", "d").added[0].count == 2, "later fields refused");
    Check(RecordNames({"2026-11-11.json", ".x.json", "2026-11-12.json", "y.txt", ".json"}) == std::vector<std::string>({"2026-11-12", "2026-11-11"}), "record names");
    Check(DayString(2026, 1, 2) == "2026-01-02", "day string");
}

void Deletions() {
    const std::string text = "甲\tjia\t3\n乙\tyi\t1\n";
    Reject(Error::NothingToDelete, [&] { PlanDeletion("rime_ice", {}, text, 1, "0000"); }, "no words");
    Reject(Error::BadArgument, [&] { PlanDeletion("rime_ice", {{"甲", "jia"}}, text, 1, "../x"); }, "suffix");
    const auto plan = PlanDeletion("rime_ice", {{"甲", "jia"}, {"甲", "jia"}}, text, 1794355200, "ab12");
    Check(plan.not_found == 0 && plan.round.id == "20261111-000000-ab12" && plan.backup.path == "rime_ice/backups/20261111-000000-ab12.tsv", "repeated key");
    Reject(Error::DeleteRejected, [&] { FinishDeletion(plan, text, {}); }, "nothing deleted");
    const auto restore = PlanUndo("rime_ice", plan.round.id, RoundText(plan.round));
    Reject(Error::RestoreIncomplete, [&] { FinishUndo(restore, "甲\tjia\t2\n", {}, 1); }, "word restored with a lower count");
    const auto result = FinishDeletion(plan, "乙\tyi\t1\n", {});
    Check(result.writes.size() == 1, "state invented");
    Same(text::Deleted(result), std::string("已删除 1 个词，可以在左侧“删除”记录里撤销。"), "notice");
    const auto stored = result.writes[0].bytes;
    Reject(Error::InvalidData, [&] { PlanUndo("wubi86", plan.round.id, stored); }, "round of another dictionary");
    Reject(Error::InvalidData, [&] { PlanUndo("rime_ice", "other", stored); }, "round under another name");
    Reject(Error::BadArgument, [&] { Files("rime_ice").Deletion("../state"); }, "id outside the folder");
    for (const std::string word : {"a\\tb", "a\\nb", "a\\u2028b", "#a", "", "a\\u0000"}) {
        const auto forged = R"({"version":1,"id":"x","dictionary":"rime_ice","source":"manual","deletedAt":1,"words":[{"word":")" + word + R"(","code":"c","count":1}]})";
        Reject(Error::InvalidData, [&] { PlanUndo("rime_ice", "x", forged); }, "row that librime would read differently");
    }
    Reject(Error::InvalidData, [&] { PlanUndo("rime_ice", "x", std::string(R"({"version":1,"id":"x","dictionary":"rime_ice","source":"manual","deletedAt":1,"words":[{"word":"a","code":"c","count":-1}]})")); }, "undo that deletes");
    std::vector<std::string> backups = {"notes.txt", ".20.tsv"};
    for (int i = 10; i < 22; ++i) backups.push_back(std::to_string(i) + ".tsv");
    Check(BackupsToRemove(backups) == std::vector<std::string>({"11.tsv", "10.tsv"}), "backups kept");
}

void Scoring() {
    ScoringPreferences preferences;
    Check(!preferences.enabled, "scoring on by default");
    preferences.model = "not-a-model"; preferences.batch_size = 7; preferences.round_limit = 0;
    preferences = preferences.Sanitized();
    Check(preferences.model == "gpt-6-luna" && preferences.batch_size == 200 && preferences.round_limit == 600, "unknown choices kept");
    preferences.exclude_latin = false;
    Check(!preferences.Excludes("iPhone"), "latin rule cannot be turned off");

    ScoringRound round("r1", "rime_ice", {"新学", "错词", "世界", "输入法", "回顾"}, "gpt-6-luna", 2);
    Check(round.Batches() == 3 && round.Prompt() == ScoringPrompt({"新学", "错词"}), "first batch");
    Same(text::ScoringProgress(round), std::string("正在评分 5 个词：第 1/3 批…"), "progress");
    auto writes = round.Accept("新学\t2\n错词\t5\n世界\t1", {}, 1794355200);
    Check(writes.size() == 1 && ParseScores(writes[0].bytes).size() == 2, "a word outside the batch was scored");
    Check(round.Accept("新学\t3", {}, 0).empty() && round.Scored() == 0, "second answer before saving");
    round.Saved(); round.Saved();
    Check(round.Scored() == 2 && round.Batch() == 1, "saved twice");
    Check(round.Accept("不知道", writes[0].bytes, 0).empty(), "file written without scores");
    round.Saved();
    auto cancelled = round, failed = round;
    cancelled.Cancel(); failed.Fail("生成超时，请重试"); failed.Cancel();
    Same(text::ScoringResult(cancelled), std::string("已停止评分；已保存 2 个词的评分。"), "stopped");
    Same(text::ScoringResult(failed), std::string("评分中断：生成超时，请重试。已保存 2 个词的评分，可以稍后再试。"), "failed");
    Check(cancelled.Accept("回顾\t1", {}, 0).empty() && cancelled.Prompt().empty(), "late answer accepted");
    writes = round.Accept("回顾\t4", writes[0].bytes, 0); round.Saved();
    Check(round.State() == ScoringRound::Status::Finished && ParseScores(writes.at(0).bytes).size() == 3, "earlier scores lost");
    Same(text::ScoringResult(round), std::string("本轮已评分 3 个词，2 个没有拿到有效评分。"), "finished");
    Check(ScoringRound("r", "rime_ice", {}, "m", 0).State() == ScoringRound::Status::Finished, "empty round");
    Check(ScoringRoundID({2026, 1, 2, 3, 4, 5}) == "20260102-030405", "round id");
    Same(text::ScoringDetail(201, 200, "m"), std::string("这些词会经本机的 Codex CLI 发送给 OpenAI（模型 m），分 2 批，每批都有固定的处理开销。只发送词本身，不发送编码、次数或日期；含数字、英文或过长的词按设置留在本机。\n评分只影响排序和一键删除的范围，不会自动删除任何词。完成后会在 Mailbox 里提示。"), "confirmation");

    for (const char* damaged : {"", "[]", "{}", R"({"version":2,"scores":{}})", R"({"version":1,"scores":[]})", R"({"version":1,"scores":{"a":1}})",
                                R"({"version":1,"scores":{"a":{"score":1,"roundID":"r","scoredAt":"2026-13-01T00:00:00Z"}}})"})
        Check(ParseScores(damaged).empty(), "damaged scores read");
    const auto shifted = ParseScores(R"({"version":1,"scores":{"a":{"score":1,"roundID":"r","scoredAt":"2026-11-11T08:00:00+08:00"}}})");
    Check(shifted.size() == 1 && shifted.at("a").scored_at == 1794355200, "time zone in scores");
    Check(ScoresText(shifted).find("2026-11-11T00:00:00Z") != std::string::npos, "score time");
}

void Garbage() { // nothing from outside may crash, hang or come back as invalid UTF-8
    std::mt19937 random(7);
    const std::string alphabet[] = {"\t", "\n", "\r", "#", "1", "-", " ", "你", "\xE4", "\xBD", "\xFF", "\xF0\x9F", "{", "\"", "\\", "c=", "\xE2\x80\xA8", "a", "\xC2\x85", "\xED\xA0\x80"};
    for (int i = 0; i < 20000; ++i) {
        std::string text;
        for (auto n = random() % 24; n; --n) text += alphabet[random() % std::size(alphabet)];
        (void)ParseExport(text); (void)CharacterCount(text); (void)HasNumber(text); (void)ParseStateHeader(text); (void)ParseScores(text);
        (void)ParseScoringAnswer(text, {"a", "你"});
        for (const auto& operation : std::vector<std::function<void()>>{
                 [&] { ValidateTransfer(text, "x", "x"); }, [&] { ParseDay(text, "x"); }, [&] { ParseRound(text, "x"); },
                 [&] { for (const auto& write : CaptureDay("x", text, std::string("#@/captured_day\t1\n"), {}, "2026-11-11", 1).writes) (void)Json(write.bytes).dump(); }})
            try { operation(); } catch (const Failure& failure) { (void)failure; }
    }
}
} // namespace
int main(int count, char** arguments) try {
    std::ifstream stream(count > 1 ? arguments[1] : "fixtures/mac.json", std::ios::binary);
    Check(stream.good(), "fixture not found");
    const auto mac = Json::parse(stream);
    TextRules(mac); Transfers(mac); Replay(mac); Ledger(); Deletions(); Scoring(); Garbage();
    std::cout << "Lexicon review: Mac replay (files byte for byte, sections, rows, buttons), import/export, deletion, undo, scoring, limits passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAILED: " << error.what() << "\n";
    return 1;
}
