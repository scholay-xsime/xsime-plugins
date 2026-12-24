// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
#include "lexicon_core.hpp"
#include "lexicon_unicode.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

namespace rimes::lexicon {
namespace {
using Json = nlohmann::json;

// MARK: UTF-8. A broken byte reads as U+FFFD, so nothing here can run past the end.
struct Scalar { char32_t value; std::size_t size; };
Scalar ScalarAt(std::string_view text, std::size_t at) {
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(text[at + i]); };
    const unsigned first = byte(0);
    if (first < 0x80) return {first, 1};
    const std::size_t size = first >= 0xF0 ? 4 : first >= 0xE0 ? 3 : 2;
    if (first < 0xC2 || first > 0xF4 || at + size > text.size()) return {0xFFFD, 0};
    char32_t value = first & (0x7Fu >> size);
    for (std::size_t i = 1; i < size; ++i) {
        if ((byte(i) & 0xC0) != 0x80) return {0xFFFD, 0};
        value = (value << 6) | (byte(i) & 0x3Fu);
    }
    if ((size == 3 && value < 0x800) || (size == 4 && value < 0x10000) || value > 0x10FFFF ||
        (value >= 0xD800 && value <= 0xDFFF)) return {0xFFFD, 0};
    return {value, size};
}
std::vector<char32_t> Scalars(std::string_view text) {
    std::vector<char32_t> result;
    for (std::size_t at = 0; at < text.size();) {
        const auto scalar = ScalarAt(text, at);
        result.push_back(scalar.value);
        at += std::max<std::size_t>(scalar.size, 1);
    }
    return result;
}
bool ValidUtf8(std::string_view text) {
    for (std::size_t at = 0; at < text.size();) {
        const auto scalar = ScalarAt(text, at);
        if (!scalar.size) return false;
        at += scalar.size;
    }
    return true;
}
std::string_view WithoutMark(std::string_view text) {
    return text.substr(0, 3) == "\xEF\xBB\xBF" ? text.substr(3) : text;
}
template <std::size_t N> bool In(const unicode::Range (&ranges)[N], char32_t value) {
    const auto* next = std::upper_bound(std::begin(ranges), std::end(ranges), value,
                                        [](char32_t v, const unicode::Range& range) { return v < range.first; });
    return next != std::begin(ranges) && value <= (next - 1)->last;
}
// Foundation's CharacterSet.whitespaces, which still has U+200B.
bool Space(char32_t c) {
    return c == ' ' || c == '\t' || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200B) || c == 0x202F || c == 0x205F || c == 0x3000;
}
bool NewLine(char32_t c) { return (c >= '\n' && c <= '\r') || c == 0x85 || c == 0x2028 || c == 0x2029; }
std::string_view Trim(std::string_view text) {
    while (!text.empty()) {
        const auto scalar = ScalarAt(text, 0);
        if (!scalar.size || !Space(scalar.value)) break;
        text.remove_prefix(scalar.size);
    }
    while (!text.empty()) {
        auto at = text.size() - 1;
        while (at && text.size() - at < 4 && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80) --at;
        const auto scalar = ScalarAt(text, at);
        if (scalar.size != text.size() - at || !Space(scalar.value)) break;
        text.remove_suffix(scalar.size);
    }
    return text;
}
// Every line, empty ones too; CR LF ends one line. `use(line)` returns nothing.
template <class Use> void EachLine(std::string_view text, Use use) {
    std::size_t start = 0;
    for (std::size_t at = 0; at < text.size();) {
        const auto scalar = ScalarAt(text, at);
        auto size = std::max<std::size_t>(scalar.size, 1);
        if (!NewLine(scalar.value)) { at += size; continue; }
        if (scalar.value == '\r' && at + 1 < text.size() && text[at + 1] == '\n') ++size;
        use(text.substr(start, at - start));
        start = at += size;
    }
    use(text.substr(start));
}
std::vector<std::string_view> Columns(std::string_view line) {
    std::vector<std::string_view> result;
    for (;;) {
        const auto tab = line.find('\t');
        result.push_back(line.substr(0, tab));
        if (tab == line.npos) return result;
        line.remove_prefix(tab + 1);
    }
}
bool Starts(std::string_view text, std::string_view prefix) { return text.substr(0, prefix.size()) == prefix; }

template <class Number> std::optional<Number> Integer(std::string_view text) {
    if (Starts(text, "+")) { text.remove_prefix(1); if (Starts(text, "-")) return {}; }
    Number value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || result.ec != std::errc() || result.ptr != text.data() + text.size()) return {};
    return value;
}
std::optional<double> Real(std::string_view text) {
    if (Starts(text, "+")) { text.remove_prefix(1); if (Starts(text, "-")) return {}; }
    double value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || result.ptr != text.data() + text.size()) return {};
    // Too small for a double counts as zero, too large as infinite.
    if (result.ec == std::errc::result_out_of_range && text.find("e-") != text.npos) return 0.0;
    if (result.ec != std::errc() || !std::isfinite(value)) return {};
    return value;
}

// MARK: JSON as Foundation writes it
constexpr double kTimeLimit = 1e14;
double Time(double value) {
    if (!std::isfinite(value) || std::fabs(value) > kTimeLimit) throw Failure(Error::BadArgument, "time");
    return value;
}
Json Seconds(double value) {
    if (std::floor(Time(value)) == value) return static_cast<std::int64_t>(value);
    return value;
}
std::string Dump(const Json& value) {
    std::string raw;
    try { raw = value.dump(); } catch (const std::exception&) { throw Failure(Error::BadArgument, "UTF-8"); }
    std::string result;
    result.reserve(raw.size());
    for (const auto c : raw) { if (c == '/') result += '\\'; result += c; }
    return result;
}
Json Parse(std::string_view bytes) {
    bytes = WithoutMark(bytes);
    return Json::parse(bytes.begin(), bytes.end(), [](int depth, Json::parse_event_t, Json&) {
        if (depth > 32) throw std::invalid_argument("depth");
        return true;
    });
}
std::int64_t Whole(const Json& value) {
    if (value.is_number_unsigned()) {
        const auto number = value.get<std::uint64_t>();
        if (number > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) throw std::out_of_range("number");
        return static_cast<std::int64_t>(number);
    }
    if (value.is_number_float()) {
        const auto number = value.get<double>();
        if (!(std::fabs(number) < 9007199254740992.0) || std::floor(number) != number) throw std::out_of_range("number");
        return static_cast<std::int64_t>(number);
    }
    if (!value.is_number_integer()) throw std::invalid_argument("number");
    return value.get<std::int64_t>();
}
double Moment(const Json& value) {
    if (!value.is_number()) throw std::invalid_argument("time");
    const auto number = value.get<double>();
    if (!(std::fabs(number) <= kTimeLimit)) throw std::out_of_range("time");
    return number;
}
const Json& Present(const Json& object, const char* name) { // null counts as absent
    static const Json absent;
    const auto found = object.find(name);
    return found == object.end() ? absent : *found;
}
Json Value(const Record& record) { return {{"word", record.key.word}, {"code", record.key.code}, {"count", record.count}}; }
Key KeyOf(const Json& value) { return {value.at("word").get<std::string>(), value.at("code").get<std::string>()}; }
std::vector<Record> Records(const Json& list) {
    if (!list.is_array()) throw std::invalid_argument("list");
    std::vector<Record> result;
    for (const auto& item : list) result.push_back({KeyOf(item), Whole(item.at("count"))});
    return result;
}

std::string Padded(std::int64_t value, std::size_t width) {
    auto text = std::to_string(value);
    return text.size() < width ? std::string(width - text.size(), '0') + text : text;
}
struct Civil { std::int64_t year; int month, day, hour, minute, second; };
Civil Utc(double seconds) {
    const auto whole = static_cast<std::int64_t>(std::floor(Time(seconds)));
    auto days = whole / 86400, rest = whole % 86400;
    if (rest < 0) { rest += 86400; --days; }
    // Gregorian calendar in 400-year eras that start on 1 March.
    days += 719468;
    const auto era = (days >= 0 ? days : days - 146096) / 146097, doe = days - era * 146097;
    const auto yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const auto doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    const auto month = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
    return {yoe + era * 400 + (month <= 2), month, static_cast<int>(doy - (153 * mp + 2) / 5 + 1),
            static_cast<int>(rest / 3600), static_cast<int>(rest / 60 % 60), static_cast<int>(rest % 60)};
}
std::int64_t DaysFromCivil(std::int64_t year, int month, int day) {
    year -= month <= 2;
    const auto era = (year >= 0 ? year : year - 399) / 400, yoe = year - era * 400;
    const std::int64_t doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}
std::string Iso(double seconds) {
    const auto t = Utc(seconds);
    return Padded(t.year, 4) + "-" + Padded(t.month, 2) + "-" + Padded(t.day, 2) + "T" + Padded(t.hour, 2) + ":" +
           Padded(t.minute, 2) + ":" + Padded(t.second, 2) + "Z";
}
double FromIso(const std::string& text) { // 2026-11-13T04:46:40Z or with +08:00
    const auto digits = [&](std::size_t at, std::size_t size) {
        int value = 0;
        for (auto i = at; i < at + size; ++i) {
            if (i >= text.size() || text[i] < '0' || text[i] > '9') throw std::invalid_argument("date");
            value = value * 10 + (text[i] - '0');
        }
        return value;
    };
    const auto mark = [&](std::size_t at, char c) { if (at >= text.size() || text[at] != c) throw std::invalid_argument("date"); };
    const int year = digits(0, 4), month = digits(5, 2), day = digits(8, 2), hour = digits(11, 2), minute = digits(14, 2), second = digits(17, 2);
    mark(4, '-'); mark(7, '-'); mark(10, 'T'); mark(13, ':'); mark(16, ':');
    if (month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59 || second > 60) throw std::invalid_argument("date");
    int offset = 0;
    if (text.size() == 25 && (text[19] == '+' || text[19] == '-')) {
        mark(22, ':');
        offset = (digits(20, 2) * 60 + digits(23, 2)) * (text[19] == '-' ? -60 : 60);
    } else if (text.size() != 20 || text[19] != 'Z') throw std::invalid_argument("date");
    return static_cast<double>(DaysFromCivil(year, month, day) * 86400 + hour * 3600 + minute * 60 + second - offset);
}

bool PlainName(std::string_view name) {
    return !name.empty() && name.size() <= 128 && name.front() != '.' && ValidUtf8(name) &&
           std::none_of(name.begin(), name.end(), [](char c) {
               return static_cast<unsigned char>(c) < 0x20 || c == 0x7F || std::string_view("/\\:*?\"<>|").find(c) != std::string_view::npos;
           });
}
bool DayName(std::string_view day) {
    if (day.size() != 10) return false;
    for (std::size_t i = 0; i < day.size(); ++i)
        if (i == 4 || i == 7 ? day[i] != '-' : day[i] < '0' || day[i] > '9') return false;
    return true;
}
std::string Checked(std::string_view text, const std::string& path, std::size_t limit = kStateLimit) {
    if (text.size() > limit) throw Failure(Error::FileTooLarge, path);
    if (!ValidUtf8(text)) throw Failure(Error::InvalidData, path);
    return std::string(WithoutMark(text));
}
// A row that librime would read as something else must never be built.
std::string ImportText(const std::vector<Record>& records, bool restore) {
    std::string result = "# Rime user dictionary export\n";
    for (const auto& record : records) {
        for (const auto* part : {&record.key.word, &record.key.code}) {
            const auto scalars = Scalars(*part);
            if (!ValidUtf8(*part) || std::any_of(scalars.begin(), scalars.end(), [](char32_t c) { return !c || c == '\t' || NewLine(c); }))
                throw Failure(Error::InvalidData, record.key.word);
        }
        if (record.key.word.empty() || record.key.word.front() == '#' || record.count <= 0) throw Failure(Error::InvalidData, record.key.word);
        result += record.key.word + "\t" + record.key.code + "\t" + (restore ? std::to_string(record.count) : "-1") + "\n";
    }
    return result;
}
std::int64_t CountOf(const Entries& entries, const Key& key) {
    const auto found = entries.find(key);
    return found == entries.end() ? 0 : found->second;
}
// Edits the state in place and keeps its day and time, so words learned since
// the last capture are still reported as new.
template <class Edit> void UpdateState(const Files& files, const std::optional<std::string>& state, double now,
                                       std::vector<FileWrite>& writes, Edit edit) {
    if (!state) return;
    const auto text = Checked(*state, files.State());
    const auto header = ParseStateHeader(text);
    if (!header) return;
    auto entries = ParseExport(text);
    edit(entries);
    writes.push_back({files.State(), StateText(files.dictionary, entries, header->day, header->captured_at.value_or(now))});
}
} // namespace

// MARK: Messages
std::string Message(Error error, std::string_view detail) {
    const std::string more(detail);
    switch (error) {
    case Error::EngineUnavailable: return "Rime 引擎尚未就绪。";
    case Error::ExportFailed: return "无法从 Rime 导出学习词库。";
    case Error::UnsafePath: return "学习词记录目录不安全：" + more;
    case Error::FileTooLarge: return "学习词记录文件超过安全大小：" + more;
    case Error::InvalidData: return "学习词记录文件无法读取：" + more;
    case Error::WriteFailed: return "学习词记录写入失败：" + more;
    case Error::NothingToDelete: return "所选的词已经不在学习词库里，没有需要删除的词。";
    case Error::DeleteRejected: return "Rime 没有接受删除请求，学习词库没有改变。";
    case Error::RoundNotFound: return "找不到这一轮删除记录。";
    case Error::AlreadyUndone: return "这一轮删除已经撤销过了。";
    case Error::RestoreIncomplete: return "只恢复了 " + more + " 个词；删除记录保留，可以再试一次。";
    case Error::TransferTooLarge: return "学习词库文件超过 64 MiB 安全上限。";
    case Error::TransferNotUtf8: return "学习词库不是 UTF-8 文本。";
    case Error::TransferHasNul: return "学习词库含有无效的 NUL 字节。";
    case Error::TransferMalformed: return "学习词库第 " + more + " 行不是 Rime 用户词典 TSV。";
    case Error::TransferEmpty: return "学习词库中没有可处理的 Rime 学习记录。";
    case Error::SnapshotWithoutDictionary: return "Rime 学习快照缺少 db_name，无法安全判断目标词库。";
    case Error::WrongDictionary: return "文件属于 " + more + "。";
    case Error::TransferExportFailed: return "Rime 未能导出学习词库。";
    case Error::TransferImportFailed: return "Rime 未能导入学习词库。";
    case Error::BadArgument: break;
    }
    return "学习词记录参数无效：" + more;
}
const std::vector<Lexicon>& MacLexicons() {
    static const std::vector<Lexicon> list = {
        {"chinese", "rime_ice", "中文学习词库", "雾凇拼音", "中文主词库 · 全拼、自然码双拼、小鹤双拼与飞耀方案共享"},
        {"wubi86", "wubi86", "五笔86学习词库", "五笔86", "五笔86 码表与独立用户词频"},
        {"english", "english", "英文学习词库", "Easy English", "英文候选、补全、生词兜底与独立学习"},
    };
    return list;
}
std::string SuggestedFileName(std::string_view product, std::string_view key) {
    return std::string(product) + "-" + std::string(key) + "-learning.tsv";
}

// MARK: Files
Files::Files(std::string name) : dictionary(std::move(name)) {
    if (!PlainName(dictionary)) throw Failure(Error::BadArgument, "dictionary");
}
std::string Files::Day(std::string_view day) const {
    if (!PlainName(day)) throw Failure(Error::BadArgument, "day");
    return Days() + "/" + std::string(day) + ".json";
}
std::string Files::Deletion(std::string_view id) const {
    if (!PlainName(id)) throw Failure(Error::BadArgument, "id");
    return Deletions() + "/" + std::string(id) + ".json";
}
std::vector<std::string> RecordNames(const std::vector<std::string>& files) {
    std::vector<std::string> result;
    for (const auto& file : files)
        if (file.size() > 5 && file.compare(file.size() - 5, 5, ".json") == 0 && PlainName(file)) result.push_back(file.substr(0, file.size() - 5));
    std::sort(result.rbegin(), result.rend());
    return result;
}

// MARK: Records
Entries ParseExport(std::string_view text) {
    Entries result;
    EachLine(WithoutMark(text), [&](std::string_view line) {
        if (line.empty() || line.front() == '#') return;
        const auto fields = Columns(line);
        if (fields.size() < 3 || fields[0].empty()) return;
        const auto count = Integer<std::int64_t>(Trim(fields[2]));
        if (!count || *count <= 0) return;
        auto& stored = result[{std::string(fields[0]), std::string(Trim(fields[1]))}];
        stored = std::max(stored, *count);
    });
    return result;
}
std::optional<StateHeader> ParseStateHeader(std::string_view text) {
    constexpr std::string_view kDay = "#@/captured_day\t", kAt = "#@/captured_at\t";
    StateHeader header;
    bool found = false;
    std::size_t lines = 0;
    EachLine(WithoutMark(text).substr(0, 512), [&](std::string_view line) {
        if (line.empty() || ++lines > 4) return;
        if (Starts(line, kDay)) { header.day = std::string(line.substr(kDay.size())); found = true; }
        else if (Starts(line, kAt)) {
            const auto at = Real(line.substr(kAt.size()));
            if (at && std::fabs(*at) <= kTimeLimit) header.captured_at = at;
        }
    });
    if (!found) return {};
    return header;
}
std::string StateText(std::string_view dictionary, const Entries& entries, std::string_view day, double at) {
    std::string result = "# RIMES learned-word review state\n#@/captured_day\t" + std::string(day) + "\n#@/captured_at\t" +
                         std::to_string(static_cast<std::int64_t>(Time(at))) + "\n#@/db_name\t" + std::string(dictionary) + "\n";
    for (const auto& entry : entries)
        result += entry.first.word + "\t" + entry.first.code + "\t" + std::to_string(entry.second) + "\n";
    return result;
}
Day ParseDay(std::string_view json, std::string_view day) {
    if (json.size() > kDayLimit) throw Failure(Error::FileTooLarge, day);
    try {
        const auto value = Parse(json);
        Day result;
        result.version = Whole(value.at("version"));
        result.day = value.at("day").get<std::string>();
        result.added = Records(value.at("added"));
        const auto& reused = value.at("reused");
        if (!reused.is_array()) throw std::invalid_argument("reused");
        for (const auto& item : reused) result.reused.push_back({KeyOf(item), Whole(item.at("fromCount")), Whole(item.at("toCount"))});
        result.last_captured_at = Moment(value.at("lastCapturedAt"));
        if (result.day == day) return result;
    } catch (const std::exception&) {}
    throw Failure(Error::InvalidData, day);
}
std::string DayText(const Day& day) {
    auto added = Json::array(), reused = Json::array();
    for (const auto& record : day.added) added.push_back(Value(record));
    for (const auto& item : day.reused)
        reused.push_back({{"word", item.key.word}, {"code", item.key.code}, {"fromCount", item.from}, {"toCount", item.to}});
    return Dump({{"version", day.version}, {"day", day.day}, {"added", added}, {"reused", reused}, {"lastCapturedAt", Seconds(day.last_captured_at)}});
}
std::string DayString(int year, int month, int day) { return Padded(year, 4) + "-" + Padded(month, 2) + "-" + Padded(day, 2); }

// MARK: Daily record
bool CaptureDue(bool records_daily, bool engine_healthy, bool has_dictionary, const std::optional<StateHeader>& state, std::string_view today) {
    return records_daily && engine_healthy && has_dictionary && (!state || state->day != today);
}
Capture CaptureDay(const std::string& dictionary, std::string_view export_text, const std::optional<std::string>& state,
                   const std::optional<std::string>& day_file, const std::string& day, double now) {
    const Files files(dictionary);
    if (!DayName(day)) throw Failure(Error::BadArgument, "day");
    const auto current = ParseExport(Checked(export_text, dictionary));
    Capture result;
    result.entries = current.size();
    const FileWrite new_state{files.State(), StateText(dictionary, current, day, now)};
    if (!state) {
        result.baseline = true;
        result.day.day = day;
        result.day.last_captured_at = now;
        result.writes.push_back(new_state);
        return result;
    }
    const auto previous = ParseExport(Checked(*state, files.State()));
    if (day_file) result.day = ParseDay(*day_file, day);
    else result.day.day = day;
    result.day.last_captured_at = now;
    std::map<Key, std::size_t> added, reused;
    for (std::size_t i = 0; i < result.day.added.size(); ++i) added.emplace(result.day.added[i].key, i);
    for (std::size_t i = 0; i < result.day.reused.size(); ++i) reused.emplace(result.day.reused[i].key, i);
    for (const auto& entry : current) {
        const auto& key = entry.first;
        const auto count = entry.second, before = CountOf(previous, key);
        if (count <= before) continue;
        const auto known = added.find(key), used = reused.find(key);
        if (known != added.end()) result.day.added[known->second].count = count;
        else if (before <= 0) { result.day.added.push_back({key, count}); ++result.added; }
        else if (used != reused.end()) result.day.reused[used->second].to = count;
        else { result.day.reused.push_back({key, before, count}); ++result.reused; }
    }
    // An unchanged day leaves no file, so the list never shows empty days.
    if (!result.day.added.empty() || !result.day.reused.empty()) result.writes.push_back({files.Day(day), DayText(result.day)});
    result.writes.push_back(new_state);
    return result;
}

// MARK: Deletion
Round ParseRound(std::string_view json, std::string_view id) {
    if (json.size() > kStateLimit) throw Failure(Error::FileTooLarge, id);
    try {
        const auto value = Parse(json);
        Round round;
        round.version = Whole(value.at("version"));
        round.id = value.at("id").get<std::string>();
        round.dictionary = value.at("dictionary").get<std::string>();
        round.source = value.at("source").get<std::string>();
        round.deleted_at = Moment(value.at("deletedAt"));
        round.words = Records(value.at("words"));
        if (const auto& undone = Present(value, "undoneAt"); !undone.is_null()) round.undone_at = Moment(undone);
        if (const auto& backup = Present(value, "backupFile"); !backup.is_null()) round.backup_file = backup.get<std::string>();
        if (round.id == id) return round;
    } catch (const std::exception&) {}
    throw Failure(Error::InvalidData, id);
}
std::string RoundText(const Round& round) {
    auto words = Json::array();
    for (const auto& record : round.words) words.push_back(Value(record));
    Json value = {{"version", round.version}, {"id", round.id}, {"dictionary", round.dictionary}, {"source", round.source},
                  {"deletedAt", Seconds(round.deleted_at)}, {"words", words}};
    if (round.undone_at) value["undoneAt"] = Seconds(*round.undone_at);
    if (round.backup_file) value["backupFile"] = *round.backup_file;
    return Dump(value);
}
std::string DeletionID(double now, std::string_view suffix) {
    if (suffix.size() != 4 || suffix.find_first_not_of("0123456789abcdef") != suffix.npos) throw Failure(Error::BadArgument, "suffix");
    const auto t = Utc(now);
    return Padded(t.year, 4) + Padded(t.month, 2) + Padded(t.day, 2) + "-" + Padded(t.hour, 2) + Padded(t.minute, 2) + Padded(t.second, 2) +
           "-" + std::string(suffix);
}
DeletionPlan PlanDeletion(const std::string& dictionary, const std::vector<Key>& keys, std::string_view export_text, double now,
                          std::string_view suffix, const std::string& source) {
    const Files files(dictionary);
    const std::set<Key> requested(keys.begin(), keys.end());
    if (requested.empty()) throw Failure(Error::NothingToDelete);
    const auto text = Checked(export_text, dictionary);
    const auto before = ParseExport(text);
    DeletionPlan plan;
    for (const auto& key : requested)
        if (const auto count = CountOf(before, key)) plan.round.words.push_back({key, count});
    if (plan.round.words.empty()) throw Failure(Error::NothingToDelete);
    plan.not_found = requested.size() - plan.round.words.size();
    plan.round.id = DeletionID(now, suffix);
    plan.round.dictionary = dictionary;
    plan.round.source = source;
    plan.round.deleted_at = now;
    plan.round.backup_file = plan.round.id + ".tsv";
    plan.backup = {files.Backups() + "/" + *plan.round.backup_file, text};
    // librime turns a negative count into a tombstone of the old count's size.
    plan.import_text = ImportText(plan.round.words, false);
    return plan;
}
DeletionResult FinishDeletion(const DeletionPlan& plan, std::string_view export_after, const std::optional<std::string>& state) {
    const Files files(plan.round.dictionary);
    const auto after = ParseExport(Checked(export_after, plan.round.dictionary));
    DeletionResult result;
    result.round = plan.round;
    auto& words = result.round.words;
    words.erase(std::remove_if(words.begin(), words.end(), [&](const Record& record) { return CountOf(after, record.key) > 0; }), words.end());
    if (words.empty()) throw Failure(Error::DeleteRejected);
    result.not_found = plan.not_found;
    result.not_deleted = plan.round.words.size() - words.size();
    result.writes.push_back({files.Deletion(result.round.id), RoundText(result.round)});
    UpdateState(files, state, plan.round.deleted_at, result.writes, [&](Entries& entries) {
        for (const auto& record : words) entries.erase(record.key);
    });
    return result;
}
std::vector<std::string> BackupsToRemove(const std::vector<std::string>& files) {
    std::vector<std::string> backups;
    for (const auto& file : files)
        if (file.size() > 4 && file.compare(file.size() - 4, 4, ".tsv") == 0 && PlainName(file)) backups.push_back(file);
    std::sort(backups.rbegin(), backups.rend());
    backups.erase(backups.begin(), backups.begin() + static_cast<std::ptrdiff_t>(std::min(kKeptBackups, backups.size())));
    return backups;
}
UndoPlan PlanUndo(const std::string& dictionary, const std::string& id, const std::optional<std::string>& round_file) {
    const Files files(dictionary);
    if (!round_file) throw Failure(Error::RoundNotFound);
    UndoPlan plan;
    plan.round = ParseRound(*round_file, id);
    if (plan.round.dictionary != dictionary) throw Failure(Error::InvalidData, files.Deletion(id));
    if (plan.round.undone_at) throw Failure(Error::AlreadyUndone);
    // librime keeps the larger count, so a word typed again keeps its newer one.
    plan.import_text = ImportText(plan.round.words, true);
    return plan;
}
UndoResult FinishUndo(const UndoPlan& plan, std::string_view export_after, const std::optional<std::string>& state, double now) {
    const Files files(plan.round.dictionary);
    const auto after = ParseExport(Checked(export_after, plan.round.dictionary));
    UndoResult result;
    result.round = plan.round;
    const auto& words = result.round.words;
    const auto restored = std::count_if(words.begin(), words.end(), [&](const Record& record) { return CountOf(after, record.key) >= record.count; });
    if (static_cast<std::size_t>(restored) != words.size())
        throw Failure(Error::RestoreIncomplete, std::to_string(restored) + " / " + std::to_string(words.size()));
    result.round.undone_at = Time(now);
    result.writes.push_back({files.Deletion(result.round.id), RoundText(result.round)});
    UpdateState(files, state, now, result.writes, [&](Entries& entries) {
        for (const auto& record : words) entries[record.key] = CountOf(after, record.key);
    });
    return result;
}

// MARK: Scoring
const std::vector<Choice>& ModelChoices() {
    static const std::vector<Choice> list = {{"gpt-6-luna", "GPT-6 Luna"}, {"gpt-5.6-luna", "GPT-5.6 Luna"}, {"gpt-6-sol", "GPT-6 Sol"}};
    return list;
}
ScoringPreferences ScoringPreferences::Sanitized() const {
    const ScoringPreferences defaults;
    auto result = *this;
    const auto& models = ModelChoices();
    if (std::none_of(models.begin(), models.end(), [&](const Choice& choice) { return choice.value == model; })) result.model = defaults.model;
    if (std::find(std::begin(kBatchSizes), std::end(kBatchSizes), batch_size) == std::end(kBatchSizes)) result.batch_size = defaults.batch_size;
    if (std::find(std::begin(kRoundLimits), std::end(kRoundLimits), round_limit) == std::end(kRoundLimits)) result.round_limit = defaults.round_limit;
    return result;
}
std::size_t CharacterCount(std::string_view text) {
    enum class Hangul { None, L, V, T };
    const auto regional = [](char32_t c) { return c >= 0x1F1E6 && c <= 0x1F1FF; };
    std::size_t count = 0, flags = 0;
    char32_t before = 0;
    bool any = false, picture = false, joined = false; // joined: picture, marks, zero-width joiner
    Hangul last = Hangul::None;
    for (const auto c : Scalars(text)) {
        const bool control = c < 0x20 || (c >= 0x7F && c < 0xA0) || c == 0x200B || NewLine(c);
        const bool after_control = any && (before < 0x20 || (before >= 0x7F && before < 0xA0) || before == 0x200B || NewLine(before));
        const bool syllable = c >= 0xAC00 && c <= 0xD7A3;
        const bool l = (c >= 0x1100 && c <= 0x115F) || (c >= 0xA960 && c <= 0xA97C), v = (c >= 0x1160 && c <= 0x11A7) || (c >= 0xD7B0 && c <= 0xD7C6),
                   t = (c >= 0x11A8 && c <= 0x11FF) || (c >= 0xD7CB && c <= 0xD7FB);
        const bool extends = In(unicode::kExtend, c), pictographic = In(unicode::kPictographic, c);
        bool joins = false;
        if (!any) joins = false;
        else if (before == '\r' && c == '\n') joins = true;
        else if (control || after_control) joins = false;
        else if (extends) joins = true;
        else if (joined && pictographic) joins = true;
        else if (regional(c) && flags % 2 == 1) joins = true;
        else if (last == Hangul::L && (l || v || syllable)) joins = true;
        else if (last == Hangul::V && (v || t)) joins = true;
        else if (last == Hangul::T && t) joins = true;
        if (!joins) ++count;
        flags = regional(c) ? flags + 1 : 0;
        joined = c == 0x200D && picture;
        if (!extends) picture = pictographic;
        last = l ? Hangul::L : syllable ? ((c - 0xAC00) % 28 ? Hangul::T : Hangul::V) : v ? Hangul::V : t ? Hangul::T : Hangul::None;
        before = c;
        any = true;
    }
    return count;
}
bool HasNumber(std::string_view text) {
    // A mark on its own never decides: Swift asks the first scalar of a character.
    const auto scalars = Scalars(text);
    for (std::size_t i = 0; i < scalars.size(); ++i)
        if (In(unicode::kNumber, scalars[i]) && (i == 0 || !In(unicode::kExtend, scalars[i]))) return true;
    return false;
}
bool ScoringPreferences::Excludes(std::string_view word) const {
    if (exclude_digits && HasNumber(word)) return true;
    if (exclude_latin && std::any_of(word.begin(), word.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); })) return true;
    return exclude_long && CharacterCount(word) > kLongWordLength;
}
Scores ParseScores(std::string_view json) {
    if (json.size() > kScoresLimit) return {};
    try {
        const auto value = Parse(json);
        if (Whole(value.at("version")) != 1 || !value.at("scores").is_object()) return {};
        Scores result;
        for (const auto& item : value.at("scores").items())
            result[item.key()] = {Whole(item.value().at("score")), item.value().at("roundID").get<std::string>(),
                                  FromIso(item.value().at("scoredAt").get<std::string>())};
        return result;
    } catch (const std::exception&) { return {}; }
}
std::string ScoresText(const Scores& scores) {
    auto values = Json::object();
    for (const auto& item : scores)
        values[item.first] = {{"score", item.second.score}, {"roundID", item.second.round_id}, {"scoredAt", Iso(item.second.scored_at)}};
    return Dump({{"version", 1}, {"scores", values}});
}
std::string ScoringPrompt(const std::vector<std::string>& words) {
    std::string list;
    for (const auto& word : words) { if (!list.empty()) list += '\n'; list += word; }
    return "你在帮一位中文输入法用户整理输入法从他的日常打字里自动学到的词。下面每行是一个学到的词或短语。\n"
           "\n"
           "给每个词打 1 到 5 分，只看词本身：\n"
           "5 = 最值得警惕：疑似错字、错误的组词边界、不该成为一个词的随意短语或半句话；\n"
           "4 = 很可能有问题；3 = 拿不准；2 = 大概正常；\n"
           "1 = 正常、常见或明显有用的词、名称或固定说法。\n"
           "\n"
           "只返回一个 block。block 的 text 里每行一个结果，格式严格为：词<TAB>分数\n"
           "逐字照抄输入中的词，不要增删、合并、改写或解释，也不要输出其他内容；title 设为 null。\n"
           "\n"
           "待评分的词（共 " + std::to_string(words.size()) + " 个）：\n" + list;
}
std::map<std::string, int> ParseScoringAnswer(std::string_view text, const std::set<std::string>& expected) {
    std::map<std::string, int> result;
    std::set<std::string> conflicting;
    EachLine(text, [&](std::string_view raw) {
        const auto line = Trim(raw);
        const auto separator = line.find_last_of("\t ");
        if (separator == line.npos) return;
        const std::string word(Trim(line.substr(0, separator)));
        const auto score = Integer<int>(Trim(line.substr(separator + 1)));
        if (!expected.count(word) || !score || *score < 1 || *score > 5) return;
        const auto stored = result.emplace(word, *score);
        if (!stored.second && stored.first->second != *score) conflicting.insert(word);
    });
    for (const auto& word : conflicting) result.erase(word); // two different scores: unscored, not guessed
    return result;
}
std::string ScoringRoundID(const LocalTime& t) {
    return Padded(t.year, 4) + Padded(t.month, 2) + Padded(t.day, 2) + "-" + Padded(t.hour, 2) + Padded(t.minute, 2) + Padded(t.second, 2);
}
ScoringRound::ScoringRound(std::string id, const std::string& dictionary, std::vector<std::string> words, std::string model, int batch_size)
    : id_(std::move(id)), model_(std::move(model)), files_(dictionary), words_(std::move(words)),
      batch_size_(static_cast<std::size_t>(std::max(batch_size, 1))) {
    if (words_.empty()) status_ = Status::Finished;
}
std::vector<std::string> ScoringRound::Current() const {
    const auto start = std::min(next_ * batch_size_, words_.size()), end = start + std::min(batch_size_, words_.size() - start);
    return {words_.begin() + static_cast<std::ptrdiff_t>(start), words_.begin() + static_cast<std::ptrdiff_t>(end)};
}
std::string ScoringRound::Prompt() const { return status_ == Status::Running ? ScoringPrompt(Current()) : std::string(); }
std::vector<FileWrite> ScoringRound::Accept(std::string_view answer, const std::optional<std::string>& scores_file, double now) {
    if (status_ != Status::Running || pending_) return {};
    const auto batch = Current();
    const auto parsed = ParseScoringAnswer(answer, {batch.begin(), batch.end()});
    std::vector<FileWrite> writes;
    if (!parsed.empty()) {
        auto merged = scores_file ? ParseScores(*scores_file) : Scores();
        for (const auto& item : parsed) merged[item.first] = {item.second, id_, now};
        writes.push_back({files_.Scores(), ScoresText(merged)});
    }
    pending_ = parsed.size();
    return writes;
}
void ScoringRound::Saved() {
    if (status_ != Status::Running || !pending_) return;
    scored_ += *pending_;
    pending_.reset();
    if (++next_ >= Batches()) status_ = Status::Finished;
}
void ScoringRound::Cancel() { if (status_ == Status::Running) status_ = Status::Cancelled; }
void ScoringRound::Fail(std::string message) {
    if (status_ != Status::Running) return;
    status_ = Status::Failed;
    message_ = std::move(message);
}

// MARK: Review
std::set<Key> CurrentlyDeleted(const std::vector<Round>& rounds, const Entries& entries) {
    std::set<Key> result;
    for (const auto& round : rounds)
        if (!round.undone_at)
            for (const auto& record : round.words) if (!entries.count(record.key)) result.insert(record.key);
    return result;
}
Library ReadLibrary(const std::string& dictionary, const FileReader& reader) {
    const Files files(dictionary);
    Library library;
    for (const auto& name : RecordNames(reader.list(files.Days())))
        if (const auto text = reader.read(files.Day(name), kDayLimit))
            try { library.days.push_back(ParseDay(*text, name)); } catch (const Failure&) {}
    for (const auto& name : RecordNames(reader.list(files.Deletions())))
        if (const auto text = reader.read(files.Deletion(name), kStateLimit))
            try { library.rounds.push_back(ParseRound(*text, name)); } catch (const Failure&) {}
    if (const auto text = reader.read(files.State(), kStateLimit); text && text->size() <= kStateLimit && ValidUtf8(*text)) {
        library.entries = ParseExport(*text);
        library.header = ParseStateHeader(*text);
    }
    if (const auto text = reader.read(files.Scores(), kScoresLimit)) library.scores = ParseScores(*text);
    library.deleted = CurrentlyDeleted(library.rounds, library.entries);
    return library;
}
std::vector<std::string> ScoringCandidates(const Library& library, const ScoringPreferences& preferences, std::size_t limit) {
    constexpr auto kNever = std::numeric_limits<std::size_t>::max();
    std::map<std::string, std::size_t> newest;
    for (std::size_t i = 0; i < library.days.size(); ++i)
        for (const auto& record : library.days[i].added) newest.emplace(record.key.word, i);
    std::map<std::string, std::int64_t> lowest;
    for (const auto& entry : library.entries) {
        const auto stored = lowest.emplace(entry.first.word, entry.second);
        stored.first->second = std::min(stored.first->second, entry.second);
    }
    std::vector<std::tuple<std::size_t, std::int64_t, std::string>> words;
    for (const auto& item : lowest) {
        if (library.scores.count(item.first) || preferences.Excludes(item.first)) continue;
        const auto day = newest.find(item.first);
        words.emplace_back(day == newest.end() ? kNever : day->second, item.second, item.first);
    }
    std::sort(words.begin(), words.end());
    std::vector<std::string> result;
    for (const auto& word : words) { if (result.size() >= limit) break; result.push_back(std::get<2>(word)); }
    return result;
}
std::vector<Section> Sections(const Library& library, std::string_view today, const Localize& localize) {
    std::vector<Section> result;
    for (const auto& day : library.days)
        result.push_back({SectionKind::Day, day.day, text::DayTitle(day.day, today),
                          "新学 " + std::to_string(day.added.size()) + " · 再用 " + std::to_string(day.reused.size())});
    if (!library.entries.empty()) result.push_back({SectionKind::All, "", "全部学习词", text::Number(library.entries.size()) + " 个"});
    for (const auto& round : library.rounds)
        result.push_back({SectionKind::Deletion, round.id, "删除 · " + text::Timestamp(round.deleted_at, localize),
                          (round.undone_at ? "已撤销 · " : "") + text::Number(round.words.size()) + " 个词"});
    return result;
}
std::vector<Row> Rows(const Library& library, const Section& section, const Compare& compare) {
    const auto by_word = [&](const Row& a, const Row& b) { return compare ? compare(a.key.word, b.key.word) < 0 : a.key.word < b.key.word; };
    std::vector<Row> rows;
    const auto add = [&](const Key& key, std::int64_t count, std::string change, bool is_new) {
        const bool gone = library.deleted.count(key) != 0;
        rows.push_back({key, count, gone ? "已删除" : std::move(change), is_new && !gone, gone, {}});
    };
    if (section.kind == SectionKind::Day) {
        const auto day = std::find_if(library.days.begin(), library.days.end(), [&](const Day& item) { return item.day == section.key; });
        if (day != library.days.end()) {
            for (const auto& record : day->added) add(record.key, record.count, "新学", true);
            std::stable_sort(rows.begin(), rows.end(), by_word);
            const auto first = static_cast<std::ptrdiff_t>(rows.size());
            for (const auto& item : day->reused) add(item.key, item.to, std::to_string(item.from) + " → " + std::to_string(item.to), false);
            std::stable_sort(rows.begin() + first, rows.end(), by_word);
        }
    } else if (section.kind == SectionKind::All) {
        for (const auto& entry : library.entries) rows.push_back({entry.first, entry.second, "", false, false, {}});
        std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return std::tie(a.count, a.key.word) < std::tie(b.count, b.key.word); });
    } else {
        const auto round = std::find_if(library.rounds.begin(), library.rounds.end(), [&](const Round& item) { return item.id == section.key; });
        if (round != library.rounds.end()) {
            for (const auto& record : round->words) {
                const bool gone = library.deleted.count(record.key) != 0;
                rows.push_back({record.key, record.count, round->undone_at ? "已撤销" : gone ? "已删除" : "已重新学会", false, gone, {}});
            }
            std::stable_sort(rows.begin(), rows.end(), by_word);
        }
    }
    for (auto& row : rows)
        if (const auto score = library.scores.find(row.key.word); score != library.scores.end()) row.score = score->second.score;
    return rows;
}
std::vector<Row> Visible(const std::vector<Row>& all, Filter filter, const std::optional<Sort>& sort, const Compare& compare) {
    std::vector<Row> rows;
    std::copy_if(all.begin(), all.end(), std::back_inserter(rows), [&](const Row& row) {
        switch (filter) {
        case Filter::UsedOnce: return row.count == 1;
        case Filter::LongPhrases: return CharacterCount(row.key.word) >= kLongPhraseLength;
        case Filter::Unscored: return !row.score;
        case Filter::Flagged: return row.score.value_or(0) >= 4;
        case Filter::Everything: break;
        }
        return true;
    });
    // Unless a column is chosen: highest score first, unscored rows after them
    // in their own order.
    const auto order = sort.value_or(Sort{Column::Score, false});
    const auto words = [&](const std::string& a, const std::string& b) { return compare ? compare(a, b) : a.compare(b); };
    const auto numbers = [](std::int64_t a, std::int64_t b) { return a < b ? -1 : a > b ? 1 : 0; };
    std::stable_sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b) {
        int result = 0;
        switch (order.column) {
        case Column::Word: result = words(a.key.word, b.key.word); break;
        case Column::Code: result = words(a.key.code, b.key.code); break;
        case Column::Change: result = words(a.change, b.change); break;
        case Column::Count: result = numbers(a.count, b.count); break;
        case Column::Score: result = numbers(a.score.value_or(0), b.score.value_or(0)); break;
        }
        return order.ascending ? result < 0 : result > 0;
    });
    return rows;
}
std::vector<Key> Deletable(const Section& section, const std::vector<Row>& selected) {
    std::vector<Key> keys;
    if (section.kind != SectionKind::Deletion)
        for (const auto& row : selected) if (!row.is_deleted) keys.push_back(row.key);
    return keys;
}
std::vector<Key> HighestScored(const Section& section, const std::vector<Row>& visible) {
    std::vector<Key> keys;
    if (section.kind != SectionKind::Deletion)
        for (const auto& row : visible) if (row.score.value_or(0) == 5 && !row.is_deleted) keys.push_back(row.key);
    return keys;
}
Actions ActionsFor(const Library& library, const Section* section, const std::vector<Row>& visible, const std::vector<Row>& selected,
                   bool scoring_enabled, bool scoring_running) {
    Actions result;
    result.show_score = scoring_enabled || scoring_running;
    if (!section) return result;
    if (section->kind == SectionKind::Deletion) {
        const auto round = std::find_if(library.rounds.begin(), library.rounds.end(), [&](const Round& item) { return item.id == section->key; });
        result.show_delete = false;
        result.show_undo = true;
        result.can_undo = !scoring_running && round != library.rounds.end() && !round->undone_at;
        return result;
    }
    result.can_delete = !scoring_running && !Deletable(*section, selected).empty();
    result.show_delete_highest = std::any_of(visible.begin(), visible.end(), [](const Row& row) { return row.score.has_value(); });
    result.can_delete_highest = !scoring_running && !HighestScored(*section, visible).empty();
    return result;
}

// MARK: Import and export
namespace {
// "c=4 d=1 t=9": the value column of a librime snapshot.
bool Packed(std::string_view value) {
    bool commits = false, weight = false, tick = false;
    while (!value.empty()) {
        const auto space = value.find(' ');
        auto field = value.substr(0, space);
        value = space == value.npos ? std::string_view() : value.substr(space + 1);
        if (field.empty()) continue;
        field.remove_prefix(std::min(field.find_first_not_of('='), field.size()));
        const auto equal = field.find('=');
        if (equal == field.npos || equal + 1 == field.size()) return false;
        const auto name = field.substr(0, equal), number = field.substr(equal + 1);
        if (name == "c") { if (const auto n = Integer<std::int64_t>(number); n && *n >= 0) commits = true; }
        else if (name == "d") { if (const auto n = Real(number); n && *n >= 0) weight = true; }
        else if (name == "t") tick = Integer<std::uint64_t>(number).has_value();
    }
    return commits && weight && tick;
}
std::optional<std::string> DeclaredDictionary(std::string_view line) {
    constexpr std::string_view kName = "#@/db_name";
    if (!Starts(line, kName)) return {};
    line.remove_prefix(kName.size());
    if (line.empty()) return {};
    const auto first = ScalarAt(line, 0).value;
    if (!Space(first) || first == 0x200B) return {};
    const auto value = Trim(line);
    if (value.empty()) return {};
    return std::string(value);
}
} // namespace
Transfer ValidateTransfer(std::string_view text, std::string_view dictionary, std::string_view display_name) {
    if (text.size() > kTransferLimit) throw Failure(Error::TransferTooLarge);
    if (text.find('\0') != text.npos) throw Failure(Error::TransferHasNul);
    if (!ValidUtf8(text)) throw Failure(Error::TransferNotUtf8);
    Transfer result;
    result.text = std::string(WithoutMark(text));
    std::size_t number = 0;
    EachLine(result.text, [&](std::string_view line) {
        ++number;
        const auto require = [&](bool condition) { if (!condition) throw Failure(Error::TransferMalformed, std::to_string(number)); };
        require(line.size() <= kTransferLineLimit);
        if (line.empty()) return;
        if (line.front() == '#') {
            if (const auto name = DeclaredDictionary(line)) {
                require(!result.dictionary || result.dictionary == name);
                result.dictionary = name;
            }
            return;
        }
        const auto columns = Columns(line);
        require(columns.size() >= 3 && !Trim(columns[0]).empty() && !columns[1].empty());
        const auto value = Trim(columns[2]);
        const auto weight = Real(value);
        const bool portable = weight && *weight >= 0;
        require(portable || Packed(value));
        require(!result.entries || result.snapshot == !portable);
        result.snapshot = !portable;
        ++result.entries;
    });
    if (!result.entries) throw Failure(Error::TransferEmpty);
    if (result.dictionary && *result.dictionary != dictionary)
        throw Failure(Error::WrongDictionary, *result.dictionary + "，不能导入到 " + std::string(display_name));
    if (result.snapshot && !result.dictionary) throw Failure(Error::SnapshotWithoutDictionary);
    return result;
}
Transfer ExportTransfer(std::string_view text, int exported, std::string_view dictionary, std::string_view display_name) {
    if (exported < 0) throw Failure(Error::TransferExportFailed);
    // The Mac accepts a snapshot here too; librime never exports one.
    auto result = ValidateTransfer(text, dictionary, display_name);
    if (exported != 0 && result.entries != static_cast<std::size_t>(exported)) throw Failure(Error::TransferExportFailed);
    result.text = "# RimeBuffer portable learning dictionary\n#@/rimebuffer_format\t1\n#@/db_name\t" + std::string(dictionary) + "\n" + result.text;
    result.dictionary = std::string(dictionary);
    return result;
}

// MARK: Texts
namespace text {
const char* FilterTitle(Filter filter) {
    switch (filter) {
    case Filter::Everything: break;
    case Filter::UsedOnce: return "只用过一次";
    case Filter::LongPhrases: return "5 字以上";
    case Filter::Unscored: return "未评分";
    case Filter::Flagged: return "评分 4–5";
    }
    return "全部";
}
const char* ColumnTitle(Column column) {
    switch (column) {
    case Column::Word: break;
    case Column::Code: return "编码";
    case Column::Count: return "次数";
    case Column::Score: return "评分";
    case Column::Change: return "变化";
    }
    return "词";
}
std::string Number(std::uint64_t value) {
    auto result = std::to_string(value);
    for (auto at = result.size(); at > 3; at -= 3) result.insert(at - 3, 1, ',');
    return result;
}
std::string DayTitle(const std::string& day, std::string_view today) {
    if (day == today) return "今天";
    const auto first = day.find('-'), second = first == day.npos ? day.npos : day.find('-', first + 1);
    if (first == 0 || second == day.npos || second == first + 1 || day.find('-', second + 1) != day.npos) return day;
    const std::string_view view(day);
    const auto month = Integer<int>(view.substr(first + 1, second - first - 1)), number = Integer<int>(view.substr(second + 1));
    if (!month || !number) return day;
    return day.substr(0, first) + " 年 " + std::to_string(*month) + " 月 " + std::to_string(*number) + " 日";
}
std::string Timestamp(double seconds, const Localize& localize) {
    const auto t = localize(seconds);
    return std::to_string(t.month) + " 月 " + std::to_string(t.day) + " 日 " + Padded(t.hour, 2) + ":" + Padded(t.minute, 2);
}
std::string Status(const std::optional<StateHeader>& state, bool records_daily, const Localize& localize) {
    if (state && state->captured_at) return "上次记录：" + Timestamp(*state->captured_at, localize);
    return records_daily ? "尚未记录" : "未开启";
}
std::string Empty(bool has_sections, bool section_has_rows, bool records_daily) {
    if (!has_sections)
        return records_daily ? "还没有记录。点“立即记录”建立第一份记录；之后每天会自动比较一次。"
                             : "打开上方的开关后，每天会把新学的词记下来。词语只保存在本机，不会发送到任何地方。";
    return section_has_rows ? "没有符合筛选条件的词。" : "这里没有词。";
}
std::string DeleteTitle(std::size_t words, bool highest_scored) {
    return (highest_scored ? "删除评分为 5 的 " : "删除 ") + Number(words) + " 个学习词？";
}
std::string Deleted(const DeletionResult& result) {
    auto text = "已删除 " + Number(result.round.words.size()) + " 个词，可以在左侧“删除”记录里撤销。";
    if (result.not_found) text += "另有 " + std::to_string(result.not_found) + " 个已不在学习词库里。";
    if (result.not_deleted) text += "还有 " + std::to_string(result.not_deleted) + " 个没有删掉，请再试一次。";
    return text;
}
std::string Restored(std::size_t words) { return "已恢复 " + Number(words) + " 个词，次数和删除前一样。"; }
std::string ScoringTitle(std::size_t words, const Service& service) {
    return "把 " + Number(words) + " 个学习词发送给 " + service.name + " 评分？";
}
std::string ScoringDetail(std::size_t words, int batch_size, const std::string& model, const Service& service) {
    const auto size = static_cast<std::size_t>(std::max(batch_size, 1));
    return "这些词会" + service.route + "（模型 " + model + "），分 " + std::to_string((words + size - 1) / size) +
           " 批，每批都有固定的处理开销。只发送词本身，不发送编码、次数或日期；含数字、英文或过长的词按设置留在本机。\n"
           "评分只影响排序和一键删除的范围，不会自动删除任何词。" +
           (service.notice_place.empty() ? std::string() : "完成后会在 " + service.notice_place + " 里提示。");
}
std::string ScoringUnavailable(const std::string& reason) { return "无法评分：" + reason; }
std::string ScoringProgress(const ScoringRound& round) {
    return "正在评分 " + Number(round.Words()) + " 个词：第 " + std::to_string(std::min(round.Batch() + 1, round.Batches())) + "/" +
           std::to_string(round.Batches()) + " 批…";
}
std::string ScoringResult(const ScoringRound& round) {
    const auto scored = Number(round.Scored());
    switch (round.State()) {
    case ScoringRound::Status::Running: break;
    case ScoringRound::Status::Finished:
        return "本轮已评分 " + scored + " 个词" + (round.Unscored() ? "，" + Number(round.Unscored()) + " 个没有拿到有效评分。" : "。");
    case ScoringRound::Status::Cancelled: return "已停止评分；已保存 " + scored + " 个词的评分。";
    case ScoringRound::Status::Failed: return "评分中断：" + round.FailureMessage() + "。已保存 " + scored + " 个词的评分，可以稍后再试。";
    }
    return ScoringProgress(round);
}
std::string ScoringNotice(const std::string& display_name, const ScoringRound& round) {
    auto text = display_name + "：本轮已评分 " + std::to_string(round.Scored()) + " 个词（" + round.Model() + "）。";
    if (round.Unscored()) text += "另有 " + std::to_string(round.Unscored()) + " 个词这次没有拿到有效评分，仍为未评分。";
    return text + "\n\n在“词库学习 › 回顾…”里按评分查看和处理。评分只影响排序和一键删除的范围，不会自动删除任何词。";
}
} // namespace text
} // namespace rimes::lexicon
