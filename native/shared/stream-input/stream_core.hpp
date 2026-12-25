// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// 意识流输入: full pinyin typed without choosing words, answered with 1 to 5
// complete readings. The rules are those of StreamInputPlugin.swift,
// StreamInputInferenceEngine.swift and StreamInputPinyinHints.swift.
//
// The caller supplies: a steady clock in milliseconds, the Rime session behind
// the local decode, the AI transport, the settings, and the text field. It
// alone checks focus, protected fields and whether the plug-in is selected; on
// any doubt it calls Session::Invalidate(). All text is UTF-8.
namespace rimes::stream {
using Time = std::int64_t; // milliseconds

inline constexpr std::size_t kMaximumRawBytes = 16 * 1024;
inline constexpr std::size_t kMaximumAnswerBytes = 1024 * 1024;
inline constexpr std::size_t kMaximumLocalBytes = 512, kMaximumLocalClauses = 8;
inline constexpr std::size_t kMinimumCandidates = 1, kMaximumCandidates = 5, kDefaultCandidates = 5;
inline constexpr std::size_t kMaximumSegments = 200;

enum class Error { Unavailable, InvalidConfiguration, InvalidResult, TooLarge, TimedOut, Cancelled, Failed };
struct Failure : std::runtime_error {
    Error code;
    explicit Failure(Error value) : std::runtime_error("Stream input failure"), code(value) {}
};
// Unavailable and InvalidConfiguration normally come with their own words.
std::string ErrorText(Error error);

// ---- Keys. Values are X11 keysyms and Rime modifier bits, as librime takes them.
inline constexpr std::int32_t kShift = 1 << 0, kControl = 1 << 2, kAlt = 1 << 3, kSuper = 1 << 6;
inline constexpr std::int32_t kUp = 0xff52, kDown = 0xff54;
struct KeyContext {
    std::optional<std::int32_t> key;
    std::int32_t modifiers = 0;
    bool buffer_enabled = false, plugin_selected = false, secure_input = false, trusted_focus = false, composing = false;
};
// PassThrough: Rime gets the key, and what Rime commits goes to Session::Insert.
// Separator: Session::Space. Untrusted: swallow the key and Session::Invalidate.
enum class KeyRoute { PassThrough, Separator, Untrusted };
KeyRoute RouteKey(const KeyContext& context);
// -1 up, 1 down, 0 neither. Only while Session::OwnsNavigation().
int NavigationDirection(std::optional<std::int32_t> key, std::int32_t modifiers);

// ---- Raw line. `soft_spaces` are byte offsets of spaces that only separate
// syllables (chord input writes them); every other space is a pause.
using Offsets = std::set<std::size_t>;
// Typed or pasted text after `prefix`: white space becomes one pause, either
// comma becomes ','. Nothing if it does not fit, holds NUL or is not UTF-8.
std::optional<std::string> AppendText(std::string_view text, std::string_view prefix, std::size_t maximum_bytes);

// ---- When to ask.
enum class Pace { Fast, Balanced, Stable };
std::string_view PaceID(Pace pace);    // stored value: fast, balanced, stable
std::string_view PaceName(Pace pace);  // 灵敏, 平衡, 稳定
Pace ParsePace(std::string_view id);   // Balanced for anything unknown
Time Debounce(Pace pace);
Time MaximumWait(Pace pace);
Time RefreshDeadline(Time last_change, Time burst_started, Pace pace = Pace::Balanced);

// ---- Pinyin hints: up to three full-coverage readings of a…z, space, comma.
struct HintSegment {
    enum class Kind { Syllable, Unrecognized, Boundary, SyllableBoundary };
    std::string spelling;
    Kind kind = Kind::Syllable;
};
using Hint = std::vector<HintSegment>;
std::vector<Hint> PinyinHints(std::string_view raw, const Offsets& soft_spaces = {}, std::size_t maximum = 3);
std::string CompactHint(const Hint& hint); // xiu'fu | [codex]
std::vector<std::string> CompactHints(std::string_view raw, const Offsets& soft_spaces = {}, std::size_t maximum = 3);

// ---- The AI request.
struct PromptInput {
    std::string raw;
    Offsets soft_spaces;
    std::size_t maximum = kDefaultCandidates;
    Pace pace = Pace::Balanced;
    bool retry = false;                // the last answer had fewer readings than MinimumGuesses
    std::vector<std::string> excluded; // readings it gave; used on a retry only
};
std::size_t MinimumGuesses(std::string_view raw, const Offsets& soft_spaces = {}, std::size_t maximum = kDefaultCandidates);
std::string Prompt(const PromptInput& input);
std::string SystemPrompt(std::size_t maximum = kDefaultCandidates);
// The chat-completions body the Mac sends for this plug-in.
std::string RequestBody(std::string_view model, std::string_view prompt, std::size_t maximum = kDefaultCandidates);

// ---- The AI answer. One block is one complete reading.
struct Block {
    int index = 0;
    std::string text;
};
bool operator==(const Block& left, const Block& right);
std::vector<Block> ValidateReadings(std::vector<Block> blocks, std::size_t maximum); // throws Failure
Block ValidateReading(Block block, std::size_t maximum);                              // throws Failure
std::vector<Block> DecodeReadings(std::string_view answer, std::size_t maximum);      // whole answer; throws Failure
std::vector<Block> PartialReadings(std::string_view answer, std::size_t maximum);     // everything received so far
std::vector<Block> MergeRetry(const std::vector<Block>& previous, const std::vector<Block>& retry, std::size_t maximum);

// ---- The local decode. The caller asks Rime for each clause's candidates.
struct Clauses {
    std::vector<std::string> clauses;    // syllables fixed with ' where they are certain
    std::vector<std::string> separators; // between clause i and i + 1: "" or "，"
};
std::optional<Clauses> SplitClauses(std::string_view raw, const Offsets& soft_spaces = {});
// The same, but nothing when the input is too long or too complex for it.
std::optional<Clauses> LocalClauses(std::string_view raw, const Offsets& soft_spaces = {});
std::optional<std::string> UsableCandidate(std::string_view raw);
std::vector<std::string> Combine(const std::vector<std::vector<std::string>>& by_clause,
                                 const std::vector<std::string>& separators, std::size_t maximum);
// Rime's candidates for every clause turned into readings; throws Failure when
// the AI has to answer instead.
std::vector<Block> LocalReadings(const Clauses& clauses, const std::vector<std::vector<std::string>>& by_clause,
                                 const std::vector<std::string>& excluded, std::size_t maximum);

// ---- Showing and delivering a reading.
std::vector<std::string> SemanticSegments(std::string_view text);
std::vector<std::string> OutputSegments(std::string_view text, std::string_view raw, const Offsets& soft_spaces = {});
struct Display {
    std::string text;
    std::optional<std::size_t> retained_tail; // UTF-16 offset where text of the previous answer begins
};
Display Reconcile(const std::optional<std::string>& baseline, std::string_view incoming);
std::optional<std::size_t> SegmentTail(std::optional<std::size_t> tail, std::size_t segment_start, std::string_view segment);
std::size_t Utf16Length(std::string_view text);
std::size_t ByteOffset(std::string_view text, std::size_t utf16_offset); // for renderers that count bytes

// ---- The whole plug-in without I/O. Single-threaded. Every input returns what
// the platform has to do now; afterwards show View() and set one timer for
// NextDeadline(). An answer names its request; answers to anything else, late
// or cancelled, change nothing.
struct Settings {
    std::size_t candidates = kDefaultCandidates;
    Pace pace = Pace::Balanced;
    // Off is what the Mac does today: only the AI answers. On asks Rime first
    // and the AI for whatever Rime declines.
    bool local_first = false;
    bool local_ready = false;
    std::optional<std::string> ai_unavailable; // why the AI cannot be asked
    std::string engine_name, delivery_key;     // for the status line
};
struct Action {
    enum class Kind { StartLocal, StartAI, Cancel };
    Kind kind = Kind::Cancel;
    std::uint64_t request = 0;
    Clauses clauses;         // StartLocal
    std::size_t maximum = 0; // candidates per clause, or readings
    std::string prompt;      // StartAI, together with SystemPrompt(maximum)
};
struct Step {
    bool handled = true; // false: not ours, let the platform go on
    bool changed = false;
    bool drained = false; // the last segment was delivered, the line is empty again
    std::vector<Action> actions;
};
enum class Phase { Unavailable, Idle, Waiting, Running, Ready, Failed };
struct Segment {
    std::uint64_t id = 0;
    std::string text;
};
struct Chip {
    std::uint64_t id = 0;
    std::string text;
    std::size_t ordinal = 0; // 1… on the first chip of each reading when there are several
    bool selected = false;
    std::optional<std::size_t> retained_tail;
};
struct Snapshot {
    Phase phase = Phase::Idle;
    std::string source, message, status;
    bool source_selected = false;
    std::vector<std::vector<Chip>> rows; // one row per reading
};
inline constexpr char kSourceRole[] = "拼", kTargetRole[] = "文", kSourceEmpty[] = "连续输入全拼",
                      kTargetEmpty[] = "等待本地解码", kWaiting[] = "等待输入停顿",
                      kProcessing[] = "推断引擎正在解码", kUpdating[] = "更新猜测";

class Session {
public:
    explicit Session(Settings settings = {});
    // Also call this when the AI or Rime becomes available or unavailable.
    Step Configure(Settings settings, Time now);
    Step Invalidate();

    Step Type(char character, Time now); // one visible ASCII character except ','
    Step Insert(std::string_view text, Time now);
    Step Space(Time now);
    Step Comma(Time now);
    Step Backspace(Time now);
    Step SelectAll();
    Step Move(int delta);
    Step Refresh(Time now);
    // Not handled means: deliver now, the reading is confirmed.
    Step Return(Time now);

    std::optional<Time> NextDeadline() const;
    Step Tick(Time now);

    Step LocalCandidates(std::uint64_t request, const std::vector<std::vector<std::string>>& by_clause, Time now);
    Step LocalFailed(std::uint64_t request, Time now);
    Step AIActivity(std::uint64_t request, std::string_view message);
    Step AIReading(std::uint64_t request, const Block& reading, Time now);
    Step AIFinished(std::uint64_t request, const std::vector<Block>& readings, Time now);
    Step AIFailed(std::uint64_t request, Error error, std::string message, Time now);

    Snapshot View() const;
    const std::string& Raw() const { return raw_; }
    bool OwnsNavigation() const { return !raw_.empty(); }
    bool CanNavigate() const;

    // Delivery: PrepareDelivery, then for each of Deliverable() ask
    // DeliverySegment again right before inserting, then report Delivered.
    std::uint64_t Generation() const { return generation_; }
    bool Incomplete() const;
    std::vector<Segment> Deliverable() const;
    Step PrepareDelivery();
    std::optional<Segment> DeliverySegment(std::uint64_t id, std::uint64_t generation) const;
    Step Delivered(const std::vector<std::uint64_t>& ids, std::uint64_t generation);

private:
    struct Job {
        std::uint64_t id = 0, revision = 0;
        std::string source;
        Settings settings;
        std::size_t index_offset = 0;
        bool usable = false, local = false, retry = false;
        Clauses clauses;
        std::vector<std::string> excluded;
    };
    struct Output {
        int index = 0;
        std::string text;
        bool incomplete = true;
    };
    struct Timer {
        Time due = 0;
        Settings settings;
    };
    struct Answer {
        std::vector<Block> blocks;
        std::optional<Error> error;
        std::string message;
    };
    Step Done(bool handled = true);
    std::optional<std::string> Unavailable() const;
    void SetIdle();
    void Mutate(std::string next, Time now);
    void Schedule(const Settings& settings, Time now);
    void Begin(const Settings& settings, Time now);
    void Start(const Settings& settings, Time now);
    void AskAI(std::uint64_t id, Time now);
    void Finish(std::uint64_t id, Answer answer, Time now);
    void FinishProvisional(const Job& job, const Answer& answer);
    bool FinishWithStored(const Job& job);
    void Accept(const std::vector<Block>& readings, const Job& job);
    void ShowIncomplete(const std::vector<Block>& readings, const Job& job);
    void LaunchPending(Time now);
    void CancelOlder(std::size_t position);
    void CancelAll();
    void StopTimers();
    void LimitReached();
    void ResetAfterPartialDelivery();
    void Keep();
    void Clear();
    void Forget();
    void ApplyLimit(std::size_t limit);
    void Rebuild(int index, const std::string& text, const std::string& source);
    void Clamp();
    void NewIntent();
    void ClearRetry();
    std::uint64_t StableID(int index);
    Job* Find(std::uint64_t id);
    bool Current(const Job& job) const { return job.revision == revision_ && job.source == raw_; }
    bool HasCurrentJob() const;
    bool ReadyMatches() const;
    std::string Status() const;

    Settings settings_;
    std::string raw_, message_, activity_, feedback_;
    bool selected_all_ = false, pending_ = false, changed_ = false;
    Phase phase_ = Phase::Idle;
    std::vector<Job> jobs_; // at most two: the one on screen and the newest
    std::vector<Action> actions_;
    std::optional<Timer> debounce_, maximum_wait_;
    std::vector<Output> outputs_;
    std::size_t position_ = 0;
    std::uint64_t next_request_ = 0, next_id_ = 0, generation_ = 0, revision_ = 0;
    std::optional<std::uint64_t> result_revision_, cancel_retried_, retry_revision_;
    std::map<int, std::uint64_t> stable_ids_;
    std::map<std::pair<int, std::size_t>, std::uint64_t> segment_ids_;
    std::map<int, std::vector<Segment>> segments_;
    std::map<int, std::string> carryover_;
    std::map<int, std::size_t> tails_;
    std::optional<int> confirmed_, locked_;
    std::vector<Block> insufficient_;
};
} // namespace rimes::stream
