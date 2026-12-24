// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
#include "stream_core.hpp"
#include "unicode_text.hpp"
#include <algorithm>
#include <iterator>

// StreamInputWorkspace.swift's state, without its focus and chord parts. A new
// request may overlap the one on screen: the old one keeps painting until the
// new one has something to show, but only the newest full answer is delivered.
namespace rimes::stream {
namespace {
constexpr char kLimitReached[] = "连续输入已达到长度上限";
constexpr char kLocalRunning[] = "本地引擎正在解码";

template <class Map> void KeepBelow(Map& map, int limit) {
    for (auto at = map.begin(); at != map.end();) at = at->first < limit ? std::next(at) : map.erase(at);
}
template <class Map> void KeepOnly(Map& map, int index) {
    for (auto at = map.begin(); at != map.end();) at = at->first == index ? std::next(at) : map.erase(at);
}
} // namespace

Session::Session(Settings settings) : settings_(std::move(settings)) {
    settings_.candidates = std::clamp(settings_.candidates, kMinimumCandidates, kMaximumCandidates);
    SetIdle();
}
Step Session::Done(bool handled) {
    Step step;
    step.handled = handled;
    step.changed = changed_;
    step.actions = std::move(actions_);
    actions_.clear();
    changed_ = false;
    return step;
}
std::optional<std::string> Session::Unavailable() const {
    return settings_.local_first && settings_.local_ready ? std::nullopt : settings_.ai_unavailable;
}
void Session::SetIdle() {
    const auto reason = Unavailable();
    phase_ = reason ? Phase::Unavailable : Phase::Idle;
    message_ = reason.value_or("");
}

Step Session::Configure(Settings settings, Time now) {
    settings.candidates = std::clamp(settings.candidates, kMinimumCandidates, kMaximumCandidates);
    settings_ = std::move(settings);
    if (locked_) return Done(); // a partly delivered answer is not built again
    CancelAll();
    StopTimers();
    NewIntent();
    activity_.clear();
    Keep();
    if (const auto reason = Unavailable(); raw_.empty() || reason) SetIdle();
    else Schedule(settings_, now);
    changed_ = true;
    return Done();
}
Step Session::Invalidate() {
    Forget();
    return Done();
}
void Session::Forget() {
    CancelAll();
    StopTimers();
    ++generation_;
    ++revision_;
    Clear();
    activity_.clear();
    feedback_.clear();
    cancel_retried_.reset();
    ClearRetry();
    raw_.clear();
    selected_all_ = false;
    phase_ = Phase::Idle;
    message_.clear();
    changed_ = true;
}

// ---- Typing
Step Session::Type(char character, Time now) {
    if (character < 0x21 || character > 0x7e || character == ',') return Done(false);
    feedback_.clear();
    ResetAfterPartialDelivery();
    if (!selected_all_ && raw_.size() >= kMaximumRawBytes) LimitReached();
    else Mutate((selected_all_ ? std::string() : raw_) + character, now);
    return Done();
}
Step Session::Insert(std::string_view text, Time now) {
    changed_ = !feedback_.empty();
    feedback_.clear();
    const bool replaces = selected_all_ || locked_;
    const auto prefix = replaces ? std::string() : raw_;
    auto next = AppendText(text, prefix, kMaximumRawBytes);
    if (!next) {
        feedback_ = AppendText(text, prefix, static_cast<std::size_t>(-1)) ? "输入内容超过 16 KB" : "这段内容无法作为意识流输入";
        changed_ = true;
        return Done();
    }
    if (*next == prefix) {
        if (replaces) { feedback_ = "剪贴板里没有可用的全拼内容"; changed_ = true; }
        return Done();
    }
    ResetAfterPartialDelivery();
    Mutate(std::move(*next), now);
    Begin(settings_, now);
    return Done();
}
Step Session::Space(Time now) {
    changed_ = !feedback_.empty();
    feedback_.clear();
    if (locked_) { ResetAfterPartialDelivery(); changed_ = true; }
    else if (selected_all_) Mutate({}, now);
    else if (raw_.empty() || raw_.back() == ' ') return Done();
    else if (raw_.size() >= kMaximumRawBytes) LimitReached();
    else { Mutate(raw_ + ' ', now); Begin(settings_, now); }
    return Done();
}
Step Session::Comma(Time now) {
    changed_ = !feedback_.empty();
    feedback_.clear();
    if (locked_) { ResetAfterPartialDelivery(); changed_ = true; }
    else if (selected_all_) Mutate({}, now);
    else if (!raw_.empty() && raw_.back() != ',' && raw_.size() < kMaximumRawBytes) {
        auto next = raw_;
        if (next.back() == ' ') next.pop_back();
        Mutate(next + ',', now);
        Begin(settings_, now);
    }
    return Done();
}
Step Session::Backspace(Time now) {
    feedback_.clear();
    if (locked_) { ResetAfterPartialDelivery(); changed_ = true; }
    else if (selected_all_) Mutate({}, now);
    else if (raw_.empty()) changed_ = true;
    else Mutate(raw_.substr(0, raw_.size() - unicode::Characters(raw_).back().size()), now);
    return Done();
}
Step Session::SelectAll() {
    changed_ = selected_all_ == raw_.empty() || !feedback_.empty();
    feedback_.clear();
    selected_all_ = !raw_.empty();
    return Done();
}
void Session::NewIntent() {
    ++generation_;
    cancel_retried_.reset();
    ClearRetry();
    confirmed_.reset();
}
void Session::Mutate(std::string next, Time now) {
    debounce_.reset(); // the longest wait keeps running through a burst
    NewIntent();
    ++revision_;
    selected_all_ = false;
    feedback_.clear();
    Keep();
    raw_ = std::move(next);
    if (!raw_.empty()) { Schedule(settings_, now); return; }
    CancelAll();
    StopTimers();
    Clear();
    activity_.clear();
    phase_ = Phase::Idle;
    message_.clear();
    changed_ = true;
}
void Session::LimitReached() {
    CancelAll();
    StopTimers();
    NewIntent();
    Clear();
    activity_.clear();
    phase_ = Phase::Failed;
    message_ = kLimitReached;
    changed_ = true;
}
// What was typed produced text that is partly in the field already, so the next
// key starts a new line instead of recreating that text.
void Session::ResetAfterPartialDelivery() {
    if (!locked_) return;
    CancelAll();
    StopTimers();
    NewIntent();
    Clear();
    raw_.clear();
    selected_all_ = false;
    ++revision_;
    activity_.clear();
    phase_ = Phase::Idle;
    message_.clear();
}

// ---- Asking
void Session::Schedule(const Settings& settings, Time now) {
    const Settings frozen = settings;
    debounce_ = Timer{now + Debounce(frozen.pace), frozen};
    if (!maximum_wait_) maximum_wait_ = Timer{now + MaximumWait(frozen.pace), frozen};
    phase_ = Phase::Waiting;
    message_.clear();
    activity_.clear();
    changed_ = true;
}
std::optional<Time> Session::NextDeadline() const {
    if (debounce_ && maximum_wait_) return std::min(debounce_->due, maximum_wait_->due);
    if (debounce_) return debounce_->due;
    if (maximum_wait_) return maximum_wait_->due;
    return std::nullopt;
}
Step Session::Tick(Time now) {
    const auto due = NextDeadline();
    if (due && *due <= now) {
        const auto settings = debounce_ && debounce_->due == *due ? debounce_->settings : maximum_wait_->settings;
        Begin(settings, now);
    }
    return Done();
}
Step Session::Refresh(Time now) {
    if (locked_ || raw_.empty()) return Done(false);
    CancelAll();
    StopTimers();
    feedback_.clear();
    NewIntent();
    Keep();
    phase_ = Phase::Waiting;
    message_.clear();
    changed_ = true;
    Begin(settings_, now);
    return Done();
}
Step Session::Return(Time now) {
    if (raw_.empty()) return Done(false);
    if (!feedback_.empty()) { feedback_.clear(); changed_ = true; }
    if (ReadyMatches()) {
        auto step = PrepareDelivery();
        step.handled = !step.handled;
        return step;
    }
    if (!HasCurrentJob()) Begin(settings_, now);
    changed_ = true;
    return Done();
}
void Session::Begin(const Settings& settings, Time now) {
    const Settings frozen = settings; // may live in a timer that is about to go
    StopTimers();
    if (raw_.empty()) return;
    if (HasCurrentJob()) { pending_ = false; return; }
    if (jobs_.size() >= 2) {
        pending_ = true;
        phase_ = Phase::Waiting;
        message_.clear();
        activity_ = "等待当前猜测首段 · 已合并最新输入";
        changed_ = true;
        return;
    }
    Start(frozen, now);
}
void Session::Start(const Settings& settings, Time now) {
    changed_ = true;
    if (const auto reason = Unavailable()) {
        phase_ = Phase::Unavailable;
        message_ = *reason;
        activity_.clear();
        return;
    }
    Keep();
    ApplyLimit(settings.candidates);
    phase_ = Phase::Running;
    message_.clear();

    Job job;
    job.id = ++next_request_;
    job.revision = revision_;
    job.source = raw_;
    job.settings = settings;
    job.retry = retry_revision_ == revision_;
    if (job.retry) {
        job.index_offset = insufficient_.size();
        for (const auto& block : insufficient_) job.excluded.push_back(block.text);
    }
    const auto id = job.id;
    auto clauses = settings_.local_first && settings_.local_ready ? LocalClauses(raw_) : std::nullopt;
    if (!clauses) {
        jobs_.push_back(std::move(job));
        AskAI(id, now);
        return;
    }
    job.local = true;
    job.clauses = *clauses;
    jobs_.push_back(std::move(job));
    activity_ = kLocalRunning;
    Action action;
    action.kind = Action::Kind::StartLocal;
    action.request = id;
    action.clauses = std::move(*clauses);
    action.maximum = settings.candidates;
    actions_.push_back(std::move(action));
}
void Session::AskAI(std::uint64_t id, Time now) {
    auto& job = *Find(id);
    job.local = false;
    if (settings_.ai_unavailable) {
        Finish(id, {{}, Error::Unavailable, *settings_.ai_unavailable}, now);
        return;
    }
    if (Current(job)) { activity_ = "正在启动 " + settings_.engine_name; changed_ = true; }
    Action action;
    action.kind = Action::Kind::StartAI;
    action.request = id;
    action.maximum = job.settings.candidates;
    action.prompt = Prompt({job.source, {}, job.settings.candidates, job.settings.pace, job.retry, job.excluded});
    actions_.push_back(std::move(action));
}
void Session::LaunchPending(Time now) {
    if (!pending_ || jobs_.size() >= 2) return;
    pending_ = false;
    if (!raw_.empty() && !HasCurrentJob()) Start(settings_, now);
}
void Session::CancelOlder(std::size_t position) {
    for (std::size_t index = 0; index < position; ++index) {
        Action action;
        action.request = jobs_[index].id;
        actions_.push_back(std::move(action));
    }
    jobs_.erase(jobs_.begin(), jobs_.begin() + static_cast<std::ptrdiff_t>(position));
}
void Session::CancelAll() {
    CancelOlder(jobs_.size());
    pending_ = false;
}
void Session::StopTimers() {
    debounce_.reset();
    maximum_wait_.reset();
}
Session::Job* Session::Find(std::uint64_t id) {
    const auto found = std::find_if(jobs_.begin(), jobs_.end(), [&](const Job& job) { return job.id == id; });
    return found == jobs_.end() ? nullptr : &*found;
}
bool Session::HasCurrentJob() const {
    return std::any_of(jobs_.begin(), jobs_.end(), [&](const Job& job) { return Current(job); });
}

// ---- Answers
Step Session::LocalCandidates(std::uint64_t request, const std::vector<std::vector<std::string>>& by_clause, Time now) {
    const auto* job = Find(request);
    if (!job || !job->local) return Done(false);
    std::vector<Block> readings;
    try { readings = LocalReadings(job->clauses, by_clause, job->excluded, job->settings.candidates); }
    catch (const Failure&) { AskAI(request, now); return Done(); }
    Finish(request, {std::move(readings), std::nullopt, {}}, now);
    return Done();
}
Step Session::LocalFailed(std::uint64_t request, Time now) {
    const auto* job = Find(request);
    if (!job || !job->local) return Done(false);
    AskAI(request, now);
    return Done();
}
Step Session::AIActivity(std::uint64_t request, std::string_view message) {
    const auto* job = Find(request);
    if (!job || job->local) return Done(false);
    std::string next = "AI 正在补全前段猜测 · 等待最新全局更新";
    if (Current(*job)) {
        std::string flat(unicode::Valid(message) ? message : std::string_view());
        for (std::size_t at = 0; (at = flat.find("\r\n", at)) != flat.npos;) flat.replace(at, 2, "  ");
        std::replace(flat.begin(), flat.end(), '\r', ' ');
        std::replace(flat.begin(), flat.end(), '\n', ' ');
        next.clear();
        std::size_t count = 0;
        for (const auto character : unicode::Characters(unicode::Trim(flat)))
            if (count++ < 100) next += character; else break;
        if (next.empty()) next = "AI 正在全局猜测";
    }
    changed_ = activity_ != next;
    activity_ = std::move(next);
    return Done();
}
Step Session::AIReading(std::uint64_t request, const Block& reading, Time now) {
    auto* job = Find(request);
    if (!job || job->local) return Done(false);
    Block block;
    try { block = ValidateReading(reading, job->settings.candidates); } catch (const Failure&) { return Done(); }
    const auto index = static_cast<std::size_t>(block.index) + job->index_offset;
    if (index >= job->settings.candidates) return Done();
    block.index = static_cast<int>(index);
    const auto position = static_cast<std::size_t>(job - jobs_.data());
    const bool newest = position + 1 == jobs_.size();
    if (newest && !job->usable) {
        Keep();
        job->usable = true;
        CancelOlder(position);
        job = &jobs_.back();
    }
    const auto carried = carryover_.find(block.index);
    auto display = Reconcile(carried == carryover_.end() ? std::nullopt : std::optional<std::string>(carried->second), block.text);
    if (display.retained_tail) tails_[block.index] = *display.retained_tail;
    else tails_.erase(block.index);
    StableID(block.index);
    const auto place = std::lower_bound(outputs_.begin(), outputs_.end(), block.index,
                                        [](const Output& output, int value) { return output.index < value; });
    if (place != outputs_.end() && place->index == block.index) { place->text = display.text; place->incomplete = true; }
    else outputs_.insert(place, {block.index, display.text, true});
    Rebuild(block.index, display.text, job->source);
    Clamp();
    activity_ = Current(*job) ? "AI 正在续写全局猜测" : "AI 正在补全前段猜测 · 等待最新全局更新";
    changed_ = true;
    if (newest) LaunchPending(now);
    return Done();
}
Step Session::AIFinished(std::uint64_t request, const std::vector<Block>& readings, Time now) {
    const auto* job = Find(request);
    if (!job || job->local) return Done(false);
    Finish(request, {readings, std::nullopt, {}}, now);
    return Done();
}
Step Session::AIFailed(std::uint64_t request, Error error, std::string message, Time now) {
    const auto* job = Find(request);
    if (!job || job->local) return Done(false);
    if (message.empty() || !unicode::Valid(message)) message = ErrorText(error);
    Finish(request, {{}, error, std::move(message)}, now);
    return Done();
}
void Session::Finish(std::uint64_t id, Answer answer, Time now) {
    const auto position = static_cast<std::size_t>(Find(id) - jobs_.data());
    const bool newest = position + 1 == jobs_.size();
    if (newest) CancelOlder(position);
    const Job job = *Find(id);
    jobs_.erase(jobs_.begin() + static_cast<std::ptrdiff_t>(newest ? 0 : position));
    changed_ = true;
    if (!answer.error) {
        try { answer.blocks = ValidateReadings(std::move(answer.blocks), job.settings.candidates); }
        catch (const Failure& failure) { answer = {{}, failure.code, ErrorText(failure.code)}; }
    }
    if (!newest || !Current(job)) {
        FinishProvisional(job, answer);
        LaunchPending(now);
        return;
    }
    if (answer.error == Error::Cancelled && cancel_retried_ != revision_) {
        cancel_retried_ = revision_;
        Keep();
        Schedule(job.settings, now);
        return;
    }
    if (answer.error) {
        if (!FinishWithStored(job)) {
            phase_ = Phase::Failed;
            message_ = answer.message;
        }
    } else if (retry_revision_ == job.revision) {
        Accept(MergeRetry(insufficient_, answer.blocks, job.settings.candidates), job);
    } else if (answer.blocks.size() < MinimumGuesses(job.source, {}, job.settings.candidates)) {
        retry_revision_ = job.revision;
        insufficient_ = answer.blocks;
        ShowIncomplete(answer.blocks, job);
        result_revision_.reset();
        phase_ = Phase::Waiting;
        message_.clear();
        activity_ = "检测到歧义 · 正在补充候选";
        Begin(job.settings, now);
        return;
    } else Accept(answer.blocks, job);
    activity_.clear();
    LaunchPending(now);
}
// The extra request failed: the first complete answer still counts, its
// unfinished successors never do.
bool Session::FinishWithStored(const Job& job) {
    if (retry_revision_ != job.revision || insufficient_.empty()) return false;
    const auto stored = insufficient_;
    Accept(stored, job);
    return true;
}
void Session::Accept(const std::vector<Block>& readings, const Job& job) {
    ShowIncomplete(readings, job);
    for (auto& output : outputs_) output.incomplete = false;
    confirmed_.reset();
    locked_.reset();
    carryover_.clear();
    tails_.clear();
    result_revision_ = job.revision;
    cancel_retried_.reset();
    ClearRetry();
    phase_ = Phase::Ready;
    message_.clear();
}
void Session::ShowIncomplete(const std::vector<Block>& readings, const Job& job) {
    outputs_.clear();
    segments_.clear();
    for (const auto& block : readings) {
        StableID(block.index);
        outputs_.push_back({block.index, block.text, true});
        Rebuild(block.index, block.text, job.source);
    }
    Clamp();
}
// An answer to an older line is worth looking at, never worth delivering.
void Session::FinishProvisional(const Job& job, const Answer& answer) {
    if (!answer.error) {
        ShowIncomplete(answer.blocks, job);
        carryover_.clear();
        tails_.clear();
        for (const auto& block : answer.blocks) { carryover_[block.index] = block.text; tails_[block.index] = 0; }
    }
    result_revision_.reset();
    cancel_retried_.reset();
    phase_ = jobs_.empty() ? Phase::Waiting : Phase::Running;
    message_.clear();
    activity_ = jobs_.empty() ? "" : "AI 正在全局猜测";
}

// ---- What is on screen
void Session::Keep() {
    carryover_.clear();
    tails_.clear();
    for (auto& output : outputs_) {
        carryover_[output.index] = output.text;
        tails_[output.index] = 0;
        output.incomplete = true;
    }
    result_revision_.reset();
    Clamp();
}
void Session::Clear() {
    outputs_.clear();
    stable_ids_.clear();
    segment_ids_.clear();
    segments_.clear();
    carryover_.clear();
    tails_.clear();
    confirmed_.reset();
    locked_.reset();
    position_ = 0;
    result_revision_.reset();
}
void Session::ClearRetry() {
    retry_revision_.reset();
    insufficient_.clear();
}
void Session::ApplyLimit(std::size_t limit) {
    const auto end = static_cast<int>(limit);
    outputs_.erase(std::remove_if(outputs_.begin(), outputs_.end(), [&](const Output& output) { return output.index >= end; }), outputs_.end());
    KeepBelow(stable_ids_, end);
    KeepBelow(segments_, end);
    KeepBelow(carryover_, end);
    KeepBelow(tails_, end);
    segment_ids_.erase(segment_ids_.lower_bound({end, 0}), segment_ids_.end());
    Clamp();
}
std::uint64_t Session::StableID(int index) {
    auto& id = stable_ids_[index];
    if (id == 0) id = ++next_id_;
    return id;
}
void Session::Rebuild(int index, const std::string& text, const std::string& source) {
    std::vector<Segment> segments;
    for (auto& part : OutputSegments(text, source)) {
        auto id = segments.empty() ? StableID(index) : segment_ids_[{index, segments.size()}];
        if (id == 0) segment_ids_[{index, segments.size()}] = id = ++next_id_;
        segments.push_back({id, std::move(part)});
    }
    segments_[index] = std::move(segments);
}
void Session::Clamp() { position_ = outputs_.empty() ? 0 : std::min(position_, outputs_.size() - 1); }

bool Session::CanNavigate() const { return phase_ == Phase::Ready && !confirmed_ && !locked_ && outputs_.size() > 1; }
Step Session::Move(int delta) {
    if (!OwnsNavigation()) return Done(false);
    changed_ = !feedback_.empty();
    feedback_.clear();
    if (!CanNavigate() || delta == 0) return Done();
    const auto last = outputs_.size() - 1;
    const auto next = delta < 0 ? position_ - std::min(position_, std::size_t{0} - static_cast<std::size_t>(delta))
                                : position_ + std::min(last - position_, static_cast<std::size_t>(delta));
    if (next != position_) {
        ++generation_; // a delivery that saw the other reading has to look again
        position_ = next;
        changed_ = true;
    }
    return Done();
}

std::string Session::Status() const {
    if (!feedback_.empty()) return feedback_;
    if (selected_all_) return "已全选拼音 · 粘贴可替换";
    switch (phase_) {
    case Phase::Unavailable:
    case Phase::Failed: return message_;
    case Phase::Idle: return "连续输入全拼，本地引擎将实时解码";
    case Phase::Waiting: return activity_.empty() ? "等待输入停顿 · 本地解码" : activity_;
    case Phase::Running: return activity_.empty() ? kProcessing : activity_;
    case Phase::Ready: break;
    }
    if (outputs_.empty()) return kTargetEmpty;
    if (locked_) return "正在逐块上屏 · 还剩 " + std::to_string(Deliverable().size()) + " 块";
    if (confirmed_) return "已确认当前答案 · " + settings_.delivery_key + " 逐块上屏";
    if (outputs_.size() > 1) return "已选 " + std::to_string(position_ + 1) + "/" + std::to_string(outputs_.size()) + " · ↑↓ 切换";
    return "结果已就绪 · " + settings_.delivery_key + " 逐块上屏";
}
Snapshot Session::View() const {
    Snapshot view;
    view.phase = phase_;
    view.source = raw_;
    view.source_selected = selected_all_;
    view.message = phase_ == Phase::Waiting || phase_ == Phase::Running ? activity_ : message_;
    view.status = Status();
    const bool several = outputs_.size() > 1, ready = phase_ == Phase::Ready;
    for (std::size_t position = 0; position < outputs_.size(); ++position) {
        const auto index = outputs_[position].index;
        const auto tail = tails_.find(index);
        const auto parent = tail == tails_.end() ? std::nullopt : std::optional<std::size_t>(tail->second);
        const auto segments = segments_.find(index);
        std::vector<Chip> row;
        std::size_t start = 0;
        if (segments != segments_.end()) {
            for (const auto& segment : segments->second) {
                Chip chip;
                chip.id = segment.id;
                chip.text = segment.text;
                chip.ordinal = several && row.empty() ? position + 1 : 0;
                chip.selected = ready && (position == position_ || confirmed_ || !several);
                chip.retained_tail = SegmentTail(parent, start, segment.text);
                start += Utf16Length(segment.text);
                row.push_back(std::move(chip));
            }
        }
        view.rows.push_back(std::move(row));
    }
    return view;
}

// ---- Delivery
bool Session::ReadyMatches() const { return phase_ == Phase::Ready && !raw_.empty() && !outputs_.empty() && result_revision_ == revision_; }
bool Session::Incomplete() const { return !raw_.empty() && (phase_ == Phase::Waiting || phase_ == Phase::Running); }
std::vector<Segment> Session::Deliverable() const {
    if (!ReadyMatches()) return {};
    const auto found = segments_.find(outputs_[position_].index);
    return found == segments_.end() ? std::vector<Segment>() : found->second;
}
Step Session::PrepareDelivery() {
    if (Deliverable().empty()) return Done(false);
    const auto chosen = outputs_[position_];
    if (confirmed_ == chosen.index) return Done();
    if (confirmed_ || locked_) return Done(false);
    confirmed_ = chosen.index;
    outputs_ = {chosen};
    position_ = 0;
    KeepOnly(segments_, chosen.index);
    KeepOnly(carryover_, chosen.index);
    KeepOnly(tails_, chosen.index);
    ++generation_;
    changed_ = true;
    return Done();
}
std::optional<Segment> Session::DeliverySegment(std::uint64_t id, std::uint64_t generation) const {
    if (generation != generation_ || !confirmed_) return std::nullopt;
    for (auto& segment : Deliverable()) if (segment.id == id) return segment;
    return std::nullopt;
}
Step Session::Delivered(const std::vector<std::uint64_t>& ids, std::uint64_t generation) {
    if (generation != generation_ || !confirmed_ || outputs_.empty()) return Done(false);
    const auto found = segments_.find(outputs_[position_].index);
    if (found == segments_.end()) return Done(false);
    auto& segments = found->second;
    const auto rest = std::remove_if(segments.begin(), segments.end(), [&](const Segment& segment) {
        return std::find(ids.begin(), ids.end(), segment.id) != ids.end();
    });
    if (rest == segments.end()) return Done(false);
    segments.erase(rest, segments.end());
    if (segments.empty()) {
        Forget();
        auto step = Done();
        step.drained = true;
        return step;
    }
    locked_ = outputs_[position_].index;
    ++generation_;
    changed_ = true;
    return Done();
}
} // namespace rimes::stream
