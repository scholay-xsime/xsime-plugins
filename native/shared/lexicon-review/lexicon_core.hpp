// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

// The rules of 词库学习 (builtin.lexicon-review): what Rime learned per day,
// deletion with undo, optional 1-5 scoring, import and export.
//
// The caller supplies: the text librime exported, the bytes of the files this
// module names, the time (seconds since 1970, UTC), the local calendar day,
// four random hex digits per deletion, and the names of the dictionaries. The
// caller writes the returned files in the given order, each one atomically and
// private to the user (0600, directories 0700, no links), and hands import
// texts to librime. Nothing here reads a file, a clock or a Rime session.
namespace rimes::lexicon {

enum class Error {
    EngineUnavailable, ExportFailed, UnsafePath, FileTooLarge, InvalidData, WriteFailed,          // ledger
    NothingToDelete, DeleteRejected, RoundNotFound, AlreadyUndone, RestoreIncomplete,             // deletion
    TransferTooLarge, TransferNotUtf8, TransferHasNul, TransferMalformed, TransferEmpty,          // import, export
    SnapshotWithoutDictionary, WrongDictionary, TransferExportFailed, TransferImportFailed,
    BadArgument                                                                                   // caller's mistake
};
// `detail` is a path, a line number or a reason, where the text has room for it.
std::string Message(Error error, std::string_view detail = {});
struct Failure : std::runtime_error {
    Error code;
    explicit Failure(Error value, std::string_view detail = {}) : std::runtime_error(Message(value, detail)), code(value) {}
};

inline constexpr char kPluginID[] = "builtin.lexicon-review", kDirectoryName[] = "lexicon-review";
inline constexpr std::size_t kStateLimit = 64 * 1024 * 1024, kDayLimit = 16 * 1024 * 1024, kScoresLimit = 16 * 1024 * 1024;
inline constexpr std::size_t kTransferLimit = 64 * 1024 * 1024, kTransferLineLimit = 64 * 1024, kKeptBackups = 10;
inline constexpr int kCheckIntervalSeconds = 30 * 60, kFirstCheckDelaySeconds = 120;

// The three dictionaries of the Mac's page, for callers that ship the same ones.
struct Lexicon { const char *key, *dictionary, *name, *title, *detail; };
const std::vector<Lexicon>& MacLexicons();
std::string SuggestedFileName(std::string_view product, std::string_view key);

// MARK: Files. Paths are relative to the lexicon-review folder and use "/".
struct FileWrite { std::string path, bytes; };
struct Files {
    explicit Files(std::string dictionary); // Failure(BadArgument) unless it is one plain folder name
    std::string dictionary;
    std::string State() const { return dictionary + "/state.tsv"; }
    std::string Scores() const { return dictionary + "/scores.json"; }
    std::string Days() const { return dictionary + "/days"; }
    std::string Deletions() const { return dictionary + "/deletions"; }
    std::string Backups() const { return dictionary + "/backups"; }
    std::string Day(std::string_view day) const;
    std::string Deletion(std::string_view id) const;
};
struct FileReader {
    std::function<std::optional<std::string>(const std::string& path, std::size_t limit)> read; // nullopt: absent or refused
    std::function<std::vector<std::string>(const std::string& directory)> list;                 // plain file names
};

// MARK: Records
struct Key {
    std::string word, code;
    bool operator<(const Key& o) const { return std::tie(word, code) < std::tie(o.word, o.code); }
    bool operator==(const Key& o) const { return word == o.word && code == o.code; }
};
using Entries = std::map<Key, std::int64_t>;
struct Record {
    Key key;
    std::int64_t count = 0;
};
struct Reuse {
    Key key;
    std::int64_t from = 0, to = 0;
};
struct Day {
    std::int64_t version = 1;
    std::string day;
    std::vector<Record> added;
    std::vector<Reuse> reused;
    double last_captured_at = 0;
};
struct StateHeader {
    std::string day;
    std::optional<double> captured_at;
};
Entries ParseExport(std::string_view text); // also reads state.tsv; positive counts only
std::optional<StateHeader> ParseStateHeader(std::string_view text); // the first 512 bytes are enough
std::string StateText(std::string_view dictionary, const Entries& entries, std::string_view day, double at);
Day ParseDay(std::string_view json, std::string_view day);
std::string DayText(const Day& day);
std::string DayString(int year, int month, int day);
std::vector<std::string> RecordNames(const std::vector<std::string>& files); // "x.json" -> "x", newest first

// MARK: Daily record
bool CaptureDue(bool records_daily, bool engine_healthy, bool has_dictionary, const std::optional<StateHeader>& state,
                std::string_view today);
struct Capture {
    bool baseline = false; // first capture: existing words are not "learned today"
    std::size_t added = 0, reused = 0, entries = 0;
    Day day;
    std::vector<FileWrite> writes;
};
Capture CaptureDay(const std::string& dictionary, std::string_view export_text, const std::optional<std::string>& state,
                   const std::optional<std::string>& day_file, const std::string& day, double now);

// MARK: Deletion and undo
struct Round {
    std::int64_t version = 1;
    std::string id, dictionary, source;
    double deleted_at = 0;
    std::vector<Record> words; // with the counts from just before the deletion
    std::optional<double> undone_at;
    std::optional<std::string> backup_file;
};
Round ParseRound(std::string_view json, std::string_view id);
std::string RoundText(const Round& round);
std::string DeletionID(double now, std::string_view suffix); // UTC stamp + four lower-case hex digits

// Order of work: export, PlanDeletion, write `backup`, import `import_text`
// into the same dictionary, export again, FinishDeletion, write `writes`, then
// remove what BackupsToRemove names.
struct DeletionPlan {
    Round round; // `words` are the targets until FinishDeletion
    std::size_t not_found = 0;
    FileWrite backup;
    std::string import_text;
};
struct DeletionResult {
    Round round;
    std::size_t not_found = 0, not_deleted = 0;
    std::vector<FileWrite> writes;
};
DeletionPlan PlanDeletion(const std::string& dictionary, const std::vector<Key>& keys, std::string_view export_text,
                          double now, std::string_view suffix, const std::string& source = "manual");
DeletionResult FinishDeletion(const DeletionPlan& plan, std::string_view export_after, const std::optional<std::string>& state);
std::vector<std::string> BackupsToRemove(const std::vector<std::string>& files);

// PlanUndo, import `import_text`, export, FinishUndo, write `writes`.
struct UndoPlan {
    Round round;
    std::string import_text;
};
struct UndoResult {
    Round round;
    std::vector<FileWrite> writes;
};
UndoPlan PlanUndo(const std::string& dictionary, const std::string& id, const std::optional<std::string>& round_file);
UndoResult FinishUndo(const UndoPlan& plan, std::string_view export_after, const std::optional<std::string>& state, double now);

// MARK: Scoring
struct Choice { const char *value, *title; };
const std::vector<Choice>& ModelChoices();
inline constexpr int kBatchSizes[] = {100, 200, 300}, kRoundLimits[] = {200, 600, 1000, 2000};
inline constexpr std::size_t kLongWordLength = 8, kLongPhraseLength = 5;
struct ScoringPreferences {
    bool enabled = false; // off until the person turns it on: words leave the computer
    std::string model = "gpt-6-luna";
    int batch_size = 200, round_limit = 600;
    bool exclude_digits = true, exclude_latin = true, exclude_long = true;
    ScoringPreferences Sanitized() const; // unknown choices become the defaults
    bool Excludes(std::string_view word) const;
};
std::size_t CharacterCount(std::string_view text); // as the Mac counts; see README
bool HasNumber(std::string_view text);

struct Score {
    std::int64_t score = 0;
    std::string round_id;
    double scored_at = 0;
};
using Scores = std::map<std::string, Score>; // by word, shared by all its codes
Scores ParseScores(std::string_view json); // empty when the file is damaged
std::string ScoresText(const Scores& scores);
std::string ScoringPrompt(const std::vector<std::string>& words);
std::map<std::string, int> ParseScoringAnswer(std::string_view text, const std::set<std::string>& expected);

struct LocalTime { int year = 1970, month = 1, day = 1, hour = 0, minute = 0, second = 0; };
std::string ScoringRoundID(const LocalTime& now);

// One round of batches, sent one after another. While Running: send Prompt(),
// pass the answer to Accept, write what it returns, call Saved. A failed write
// or request goes to Fail. Calls after the end do nothing.
class ScoringRound {
public:
    enum class Status { Running, Finished, Cancelled, Failed };
    ScoringRound(std::string id, const std::string& dictionary, std::vector<std::string> words, std::string model, int batch_size);
    Status State() const { return status_; }
    const std::string& ID() const { return id_; }
    const std::string& Model() const { return model_; }
    std::size_t Words() const { return words_.size(); }
    std::size_t Batches() const { return (words_.size() + batch_size_ - 1) / batch_size_; }
    std::size_t Batch() const { return next_; } // finished batches
    std::size_t Scored() const { return scored_; }
    std::size_t Unscored() const { return words_.size() - scored_; }
    const std::string& FailureMessage() const { return message_; }
    std::string Prompt() const;
    std::vector<FileWrite> Accept(std::string_view answer, const std::optional<std::string>& scores_file, double now);
    void Saved();
    void Cancel();
    void Fail(std::string message);
private:
    std::vector<std::string> Current() const;
    std::string id_, model_, message_;
    Files files_;
    std::vector<std::string> words_;
    std::size_t batch_size_, next_ = 0, scored_ = 0;
    std::optional<std::size_t> pending_;
    Status status_ = Status::Running;
};

// MARK: Review window
struct Library {
    std::vector<Day> days;     // newest first
    Entries entries;           // the last capture
    std::vector<Round> rounds; // newest first
    Scores scores;
    std::set<Key> deleted;     // by a round that stands, and not learned again since
    std::optional<StateHeader> header;
};
Library ReadLibrary(const std::string& dictionary, const FileReader& files); // skips damaged records
std::set<Key> CurrentlyDeleted(const std::vector<Round>& rounds, const Entries& entries);
std::vector<std::string> ScoringCandidates(const Library& library, const ScoringPreferences& preferences, std::size_t limit);

using Localize = std::function<LocalTime(double seconds)>;
// <0, 0, >0 in the order of the person's language, numbers by value. Without
// one, words are ordered by code point.
using Compare = std::function<int(const std::string&, const std::string&)>;
enum class SectionKind { Day, All, Deletion };
struct Section {
    SectionKind kind = SectionKind::All;
    std::string key; // day or round id
    std::string title, detail;
};
struct Row {
    Key key;
    std::int64_t count = 0;
    std::string change;
    bool is_new = false, is_deleted = false;
    std::optional<std::int64_t> score;
};
enum class Filter { Everything, UsedOnce, LongPhrases, Unscored, Flagged };
enum class Column { Word, Code, Count, Score, Change };
struct Sort {
    Column column = Column::Word;
    bool ascending = true;
};
std::vector<Section> Sections(const Library& library, std::string_view today, const Localize& localize);
std::vector<Row> Rows(const Library& library, const Section& section, const Compare& compare = {});
std::vector<Row> Visible(const std::vector<Row>& rows, Filter filter, const std::optional<Sort>& sort = {}, const Compare& compare = {});
std::vector<Key> Deletable(const Section& section, const std::vector<Row>& selected);
std::vector<Key> HighestScored(const Section& section, const std::vector<Row>& visible);
struct Actions {
    bool show_delete = true, can_delete = false, show_undo = false, can_undo = false;
    bool show_score = false, show_delete_highest = false, can_delete_highest = false;
};
Actions ActionsFor(const Library& library, const Section* section, const std::vector<Row>& visible,
                   const std::vector<Row>& selected, bool scoring_enabled, bool scoring_running);

// MARK: Import and export of learning data
struct Transfer {
    std::string text; // what to hand to librime, from a private copy
    std::size_t entries = 0;
    std::optional<std::string> dictionary; // the file says which one it belongs to
    bool snapshot = false; // restore as *.userdb.txt instead of importing
};
Transfer ValidateTransfer(std::string_view text, std::string_view dictionary, std::string_view display_name);
// `exported` is librime's count. The result is the file for the person.
Transfer ExportTransfer(std::string_view text, int exported, std::string_view dictionary, std::string_view display_name);

// MARK: Texts
namespace text {
inline constexpr char kWindowTitle[] = "学习词回顾", kPluginName[] = "词库学习", kRecordDaily[] = "每天记录新学的词（只保存在本机）",
    kCaptureNow[] = "立即记录", kDelete[] = "删除所选…", kUndo[] = "撤销这一轮", kScore[] = "评分…", kStopScoring[] = "停止评分",
    kDeleteHighest[] = "删除评分为 5 的…", kFooter[] = "选中词后按 Delete 键或点“删除所选…”。删除前会自动备份，可以撤销。",
    kDeleteDetail[] = "删除前会自动备份当前学习词库，之后可以在左侧的“删除”记录里撤销。\n以后再输入这些词时，Rime 会按原来的次数把它们恢复。",
    kNothingToScore[] = "没有需要评分的词：都已评分，或被排除规则留在本机。", kScoringNoticeTitle[] = "学习词评分完成",
    kCaptureFailed[] = "无法记录学习词", kDeleteFailed[] = "无法删除学习词", kUndoFailed[] = "无法撤销删除";
const char* FilterTitle(Filter filter);
const char* ColumnTitle(Column column);
std::string Number(std::uint64_t value); // 34,784
std::string DayTitle(const std::string& day, std::string_view today);
std::string Timestamp(double seconds, const Localize& localize); // 11 月 12 日 02:06
std::string Status(const std::optional<StateHeader>& state, bool records_daily, const Localize& localize);
std::string Empty(bool has_sections, bool section_has_rows, bool records_daily);
std::string DeleteTitle(std::size_t words, bool highest_scored = false);
std::string Deleted(const DeletionResult& result);
std::string Restored(std::size_t words);
// Who receives the words. The defaults are the Mac's; a platform that asks
// another service must say so here.
struct Service {
    std::string name = "ChatGPT", route = "经本机的 Codex CLI 发送给 OpenAI", notice_place = "Mailbox";
};
std::string ScoringTitle(std::size_t words, const Service& service = {});
std::string ScoringDetail(std::size_t words, int batch_size, const std::string& model, const Service& service = {});
std::string ScoringUnavailable(const std::string& reason);
std::string ScoringProgress(const ScoringRound& round);
std::string ScoringResult(const ScoringRound& round); // for the footer, once it ended
std::string ScoringNotice(const std::string& display_name, const ScoringRound& round); // counts only, never words
} // namespace text
} // namespace rimes::lexicon
