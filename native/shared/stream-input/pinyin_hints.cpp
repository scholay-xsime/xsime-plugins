// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
#include "stream_core.hpp"
#include <algorithm>
#include <array>

namespace rimes::stream {
namespace {
constexpr std::size_t kBeamWidth = 24, kMaximumAnalyzedBytes = 512;
constexpr std::size_t kNone = static_cast<std::size_t>(-1);
constexpr std::uint64_t kHashStart = 14695981039346656037ULL, kHashPrime = 1099511628211ULL;
using Kind = HintSegment::Kind;

// Tone-free syllables. Single-consonant interjections are left out: they make
// ordinary English look like pinyin.
constexpr char kSyllables[] =
    "a ai an ang ao "
    "ba bai ban bang bao bei ben beng bi bian biao bie bin bing bo bu "
    "ca cai can cang cao ce cen ceng cha chai chan chang chao che chen cheng chi chong chou chu chua chuai chuan "
    "chuang chui chun chuo ci cong cou cu cuan cui cun cuo "
    "da dai dan dang dao de dei den deng di dia dian diao die ding diu dong dou du duan dui dun duo "
    "e ei en eng er "
    "fa fan fang fei fen feng fo fou fu "
    "ga gai gan gang gao ge gei gen geng gong gou gu gua guai guan guang gui gun guo "
    "ha hai han hang hao he hei hen heng hong hou hu hua huai huan huang hui hun huo "
    "ji jia jian jiang jiao jie jin jing jiong jiu ju juan jue jun "
    "ka kai kan kang kao ke ken keng kong kou ku kua kuai kuan kuang kui kun kuo "
    "la lai lan lang lao le lei leng li lia lian liang liao lie lin ling liu lo long lou lu luan lue lun luo lv lve "
    "ma mai man mang mao me mei men meng mi mian miao mie min ming miu mo mou mu "
    "na nai nan nang nao ne nei nen neng ni nian niang niao nie nin ning niu nong nou nu nuan nue nuo nv nve "
    "o ou "
    "pa pai pan pang pao pei pen peng pi pian piao pie pin ping po pou pu "
    "qi qia qian qiang qiao qie qin qing qiong qiu qu quan que qun "
    "ran rang rao re ren reng ri rong rou ru ruan rui run ruo "
    "sa sai san sang sao se sen seng sha shai shan shang shao she shei shen sheng shi shou shu shua shuai shuan "
    "shuang shui shun shuo si song sou su suan sui sun suo "
    "ta tai tan tang tao te teng ti tian tiao tie ting tong tou tu tuan tui tun tuo "
    "wa wai wan wang wei wen weng wo wu "
    "xi xia xian xiang xiao xie xin xing xiong xiu xu xuan xue xun "
    "ya yan yang yao ye yi yin ying yo yong you yu yuan yue yun "
    "za zai zan zang zao ze zei zen zeng zha zhai zhan zhang zhao zhe zhei zhen zheng zhi zhong zhou zhu zhua zhuai "
    "zhuan zhuang zhui zhun zhuo zi zong zou zu zuan zui zun zuo ";

struct Range {
    std::size_t first = 0, end = 0;
    Kind kind = Kind::Syllable;
    bool Boundary() const { return kind == Kind::Boundary || kind == Kind::SyllableBoundary; }
};
// One step of a finished path; paths share their beginnings through `previous`.
struct Node {
    Range range;
    std::size_t previous = kNone, count = 0;
    std::uint64_t signature = 0;
};
struct Path {
    Node tail; // count 0 while the path is empty
    int score = 0;
    std::size_t unknown_bytes = 0, unknown_segments = 0;
};

Node Link(const std::vector<Node>& nodes, Range range, std::size_t previous) {
    auto value = previous == kNone ? kHashStart : nodes[previous].signature;
    const auto mix = [&](std::uint64_t part) { value = (value ^ part) * kHashPrime; };
    mix(range.first);
    mix(range.end);
    mix(range.kind == Kind::Syllable ? 1 : 0);
    mix(range.kind == Kind::Boundary ? 2 : 0);
    mix(range.kind == Kind::SyllableBoundary ? 4 : 0);
    return {range, previous, previous == kNone ? 1 : nodes[previous].count + 1, value};
}
bool Before(const Path& left, const Path& right) {
    if (left.score != right.score) return left.score > right.score;
    if (left.unknown_bytes != right.unknown_bytes) return left.unknown_bytes < right.unknown_bytes;
    if (left.unknown_segments != right.unknown_segments) return left.unknown_segments < right.unknown_segments;
    if (left.tail.count != right.tail.count) return left.tail.count < right.tail.count;
    if (left.tail.count != 0) {
        const auto &a = left.tail.range, &b = right.tail.range;
        if (a.Boundary() != b.Boundary()) return b.Boundary();
        if ((a.kind == Kind::Syllable) != (b.kind == Kind::Syllable)) return a.kind == Kind::Syllable;
        if (a.end - a.first != b.end - b.first) return a.end - a.first > b.end - b.first;
    }
    return left.tail.signature < right.tail.signature;
}
void Add(std::vector<Path>& beam, const Path& path) {
    if (beam.size() == kBeamWidth && !Before(path, beam.back())) return;
    beam.insert(std::upper_bound(beam.begin(), beam.end(), path, Before), path);
    if (beam.size() > kBeamWidth) beam.pop_back();
}

using Inventory = std::array<std::vector<std::string_view>, 26>;
const Inventory& Syllables() {
    static const Inventory inventory = [] {
        Inventory result;
        const std::string_view all = kSyllables;
        for (std::size_t at = 0; at < all.size();) {
            const auto end = std::min(all.find(' ', at), all.size());
            if (end > at) result[static_cast<std::size_t>(all[at] - 'a')].push_back(all.substr(at, end - at));
            at = end + 1;
        }
        for (auto& group : result)
            std::sort(group.begin(), group.end(), [](std::string_view left, std::string_view right) {
                return left.size() != right.size() ? left.size() > right.size() : left < right;
            });
        return result;
    }();
    return inventory;
}
std::vector<Range> Ranges(const std::vector<Node>& nodes, const Path& path) {
    std::vector<Range> result;
    if (path.tail.count == 0) return result;
    result.reserve(path.tail.count);
    result.push_back(path.tail.range);
    for (auto at = path.tail.previous; at != kNone; at = nodes[at].previous) result.push_back(nodes[at].range);
    std::reverse(result.begin(), result.end());
    return result;
}
// Tiny accidental syllables between two unknown spans belong to one foreign word.
std::vector<Range> JoinIslands(std::vector<Range> ranges) {
    for (std::size_t at = 0; at < ranges.size();) {
        if (ranges[at].kind != Kind::Unrecognized) { ++at; continue; }
        auto closing = at + 1;
        while (closing < ranges.size() && ranges[closing].kind == Kind::Syllable) ++closing;
        if (closing < ranges.size() && !ranges[closing].Boundary() &&
            ranges[closing].end - ranges[at].first <= 12 && closing - at - 1 <= 3) {
            ranges[at].end = ranges[closing].end;
            ranges.erase(ranges.begin() + static_cast<std::ptrdiff_t>(at) + 1,
                         ranges.begin() + static_cast<std::ptrdiff_t>(closing) + 1);
        } else ++at;
    }
    // One impossible last letter: the syllable before it was part of a short word.
    if (ranges.size() >= 2 && ranges.back().kind == Kind::Unrecognized && ranges.back().end - ranges.back().first == 1) {
        auto& previous = ranges[ranges.size() - 2];
        if (previous.kind == Kind::Syllable && ranges.back().end - previous.first <= 4) {
            previous = {previous.first, ranges.back().end, Kind::Unrecognized};
            ranges.pop_back();
        }
    }
    return ranges;
}
Hint Materialize(const std::vector<Range>& ranges, std::string_view raw) {
    Hint hint;
    hint.reserve(ranges.size());
    for (const auto& range : ranges)
        hint.push_back({std::string(raw.substr(range.first, range.end - range.first)), range.kind});
    return hint;
}
} // namespace

std::string CompactHint(const Hint& hint) {
    std::string result, clause;
    const auto add = [&](const std::string& text) { if (!clause.empty()) clause += '\''; clause += text; };
    for (const auto& segment : hint) {
        if (segment.kind == Kind::Syllable) add(segment.spelling);
        else if (segment.kind == Kind::Unrecognized) add("[" + segment.spelling + "]");
        else if (segment.kind == Kind::Boundary) { result += clause + " | "; clause.clear(); }
    }
    return result + clause;
}

std::vector<Hint> PinyinHints(std::string_view raw, const Offsets& soft_spaces, std::size_t maximum) {
    const auto limit = std::min<std::size_t>(maximum, 3);
    if (limit == 0 || raw.empty() || raw.size() > kMaximumAnalyzedBytes) return {};
    if (!std::all_of(raw.begin(), raw.end(), [](char c) { return (c >= 'a' && c <= 'z') || c == ' ' || c == ','; })) return {};

    std::vector<Node> nodes;
    std::vector<std::vector<Path>> beams(raw.size() + 1);
    beams[0].push_back({});
    for (std::size_t at = 0; at < raw.size(); ++at) {
        for (const auto& path : beams[at]) {
            auto tail = kNone;
            if (path.tail.count != 0) { tail = nodes.size(); nodes.push_back(path.tail); }
            if (raw[at] == ' ' || raw[at] == ',') {
                const bool soft = raw[at] == ' ' && soft_spaces.count(at) != 0;
                auto next = path;
                next.tail = Link(nodes, {at, at + 1, soft ? Kind::SyllableBoundary : Kind::Boundary}, tail);
                Add(beams[at + 1], next);
                continue;
            }
            for (const auto syllable : Syllables()[static_cast<std::size_t>(raw[at] - 'a')]) {
                if (raw.compare(at, syllable.size(), syllable) != 0) continue;
                auto next = path;
                next.tail = Link(nodes, {at, at + syllable.size(), Kind::Syllable}, tail);
                next.score += static_cast<int>(syllable.size()) * 60 - (syllable.size() == 1 ? 70 : 40);
                Add(beams[at + syllable.size()], next);
            }
            auto unknown = path;
            ++unknown.unknown_bytes;
            unknown.score -= 50;
            if (tail != kNone && path.tail.range.kind == Kind::Unrecognized) {
                unknown.tail = Link(nodes, {path.tail.range.first, at + 1, Kind::Unrecognized}, path.tail.previous);
            } else {
                // Starting an unknown span is expensive, so that foreign words stay whole.
                unknown.score -= 240;
                ++unknown.unknown_segments;
                unknown.tail = Link(nodes, {at, at + 1, Kind::Unrecognized}, tail);
            }
            Add(beams[at + 1], unknown);
        }
    }

    const auto& ranked = beams[raw.size()];
    if (ranked.empty()) return {};
    const auto& best = ranked.front();
    const auto window = std::min(240, std::max(110, static_cast<int>(raw.size()) * 16));
    std::vector<Hint> result{Materialize(JoinIslands(Ranges(nodes, best)), raw)};
    std::set<std::string> seen{CompactHint(result.front())};
    for (const auto& path : ranked) {
        if (result.size() == limit) break;
        if (path.score < best.score - window) continue;
        if (best.unknown_bytes != 0 && (path.unknown_bytes != best.unknown_bytes || path.unknown_segments != best.unknown_segments)) continue;
        auto hint = Materialize(Ranges(nodes, path), raw);
        if (seen.insert(CompactHint(hint)).second) result.push_back(std::move(hint));
    }
    return result;
}
std::vector<std::string> CompactHints(std::string_view raw, const Offsets& soft_spaces, std::size_t maximum) {
    std::vector<std::string> result;
    for (const auto& hint : PinyinHints(raw, soft_spaces, maximum)) result.push_back(CompactHint(hint));
    return result;
}
} // namespace rimes::stream
