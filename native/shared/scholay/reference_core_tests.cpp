// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
// Usage: reference_core_tests <path of fixtures/reference_mac.json, written by the Swift source>
#include "reference_core.hpp"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
using namespace rimes::reference;
using Json = nlohmann::json;
namespace {
void Check(bool condition, const std::string& message) { if (!condition) throw std::runtime_error(message); }
template<class F> std::string Caught(F operation) {
    try { operation(); } catch (const Failure& failure) { return failure.what(); }
    return "nothing thrown";
}
std::string Str(const Json& value) { return value.get<std::string>(); }
std::optional<std::string> Text(const Json& value) { return value.is_null() ? std::nullopt : std::optional<std::string>(value.get<std::string>()); }
Paper ReadPaper(const Json& value) {
    Paper paper;
    paper.id = value.at("id"); paper.source = value.at("source"); paper.title = value.at("title");
    paper.abstract = Text(value.at("abstract")); paper.venue = Text(value.at("venue"));
    paper.doi = Text(value.at("doi")); paper.url = Text(value.at("url"));
    if (!value.at("year").is_null()) paper.year = value.at("year").get<std::int64_t>();
    if (!value.at("authors").is_null()) for (const auto& author : value.at("authors")) paper.authors.push_back(author.at("name"));
    return paper;
}
std::vector<Paper> ReadPapers(const Json& values) {
    std::vector<Paper> papers;
    for (const auto& value : values) papers.push_back(ReadPaper(value));
    return papers;
}
// The Mac writes object keys in a random order: compare the fixed words and the JSON values apart.
void SamePrompt(const std::string& actual, const std::string& expected) {
    const auto lines = [](const std::string& text) {
        std::vector<std::string> result;
        for (std::size_t at = 0; at <= text.size();) { const auto end = std::min(text.find('\n', at), text.size()); result.push_back(text.substr(at, end - at)); at = end + 1; }
        return result;
    };
    const auto a = lines(actual), e = lines(expected);
    Check(a.size() == e.size() && a[0] == e[0] && a[1] == e[1], "prompt words or viewpoint differ");
    if (a.size() == 2) return;
    const std::string label = "EVIDENCE_JSON: ";
    Check(a.size() == 3 && a[2].rfind(label, 0) == 0 && a[2].size() == e[2].size(), "evidence line differs");
    Check(Json::parse(a[2].substr(label.size())) == Json::parse(e[2].substr(label.size())), "evidence differs");
}
void Replay(const Json& mac) {
    for (const auto& value : mac.at("searches")) {
        const std::string body = value.at("body");
        if (value.contains("error")) Check(Caught([&] { ParseSearchResponse(value.at("status"), body); }) == Str(value.at("error")), "search error: " + body);
        else Check(ParseSearchResponse(value.at("status"), body) == ReadPapers(value.at("papers")), "search papers: " + body);
    }
    const auto& wire = mac.at("request");
    const std::string key = "sk-" + std::string(64, '0');
    const auto request = SearchRequest(wire.at("query").get<std::string>(), key);
    Check(request.method + " " + request.URL() + " " + std::to_string(request.timeout_seconds) == Str(wire.at("line")), "request line");
    Check(request.headers[0].second == Str(wire.at("authorization")) && request.headers[1].second == Str(wire.at("type")), "headers");
    Check(Json::parse(request.body) == wire.at("body"), "request body");
    Check(request.Description().find("sk-") == std::string::npos, "key in the description");
    const auto prompt_papers = ReadPapers(mac.at("promptPapers"));
    for (const auto& value : mac.at("prompts")) {
        const std::string viewpoint = value.at("viewpoint");
        SamePrompt(QueryPrompt(viewpoint), value.at("query"));
        SamePrompt(RewritePrompt(viewpoint, viewpoint == " x " ? prompt_papers : std::vector<Paper>{prompt_papers[0]}), value.at("rewrite"));
    }
    for (const auto& value : mac.at("queries")) {
        const auto blocks = value.at("blocks").get<std::vector<std::string>>();
        if (value.contains("error")) Check(Caught([&] { SearchQuery(blocks); }) == Str(value.at("error")), "query accepted: " + blocks[0]);
        else Check(SearchQuery(blocks) == Str(value.at("query")), "query: " + blocks[0]);
    }
    const auto papers = ReadPapers(mac.at("papers"));
    for (const auto& value : mac.at("renders")) {
        const auto blocks = value.at("blocks").get<std::vector<std::string>>();
        const auto style = ParseStyle(value.at("style").get<std::string>());
        const auto label = value.at("style").get<std::string>() + ": " + blocks[0].substr(0, 60);
        if (value.contains("error")) { Check(Caught([&] { Render(blocks, papers, style); }) == Str(value.at("error")), label); continue; }
        const auto sections = Render(blocks, papers, style);
        Check(sections.body == Str(value.at("body")), label + "\n" + sections.body);
        Check(sections.references == Str(value.at("references")), label + "\n" + sections.references + "\n" + value.at("references").get<std::string>());
    }
    std::size_t index = 0;
    for (const auto& style : mac.at("styles")) {
        Check(StyleID(Styles().at(index)) == style.at(0).get<std::string>() && StyleTitle(Styles().at(index)) == style.at(1).get<std::string>(), "style names");
        ++index;
    }
    Check(index == Styles().size() && ParseStyle("unknown") == Style::GBT7714, "style list");
}
void Limits() {
    Check(!KeyProblem("") && !KeyProblem("sk-" + std::string(64, 'F')), "good key refused");
    for (const auto& key : {std::string("sk-1"), "sk-" + std::string(64, 'g'), "sk-" + std::string(64, 'a') + "\n", std::string(67, 'a')})
        Check(KeyProblem(key) == "请填写完整的 Minicod API Key", "bad key accepted");
    Check(Caught([] { SearchRequest("q", "sk-1\r\nX: y"); }) == Message(Error::MissingKey), "header injection");
    Check(Caught([] { ParseSearchResponse(200, std::string(kResponseLimit + 1, ' ')); }) == Message(Error::InvalidResponse), "large answer");
    Check(Caught([] { ParseSearchResponse(200, std::string(1'000'000, '[')); }) == Message(Error::InvalidResponse), "deep answer");
    Check(Caught([] { ParseSearchResponse(200, "{\"success\":true,\"data\":{\"items\":[{\"id\":\"\xff\"}]}}"); }) == Message(Error::InvalidResponse), "invalid UTF-8");
    Check(Caught([] { SearchQuery({"a\xff"}); }) == Message(Error::InvalidSearchQuery), "invalid UTF-8 query");
    Paper paper; paper.id = "p"; paper.source = "s"; paper.title = std::string(20'000, 't'); paper.abstract = "a";
    Check(Caught([&] { Render({"x[[1]]"}, {paper}, Style::GBT7714); }) == Message(Error::InvalidGeneratedCitation), "large references");
    Check(Caught([&] { Render({"x[[1]]\xc3"}, {paper}, Style::GBT7714); }) == Message(Error::InvalidGeneratedCitation), "invalid UTF-8 answer");
}
void Steps() {
    const std::string key = "sk-" + std::string(64, 'a'), found =
        R"({"success":true,"data":{"items":[{"id":"1","source":"stc","title":"Sleep","abstract":"Loss impairs memory.","year":2022,"authors":[{"name":"Jane Smith"}]}]}})";
    Job job;
    Check(job.Status(true, true) == "输入一个观点" && job.Status(false, true) == "可以检索并生成" && job.Status(false, false) == Message(Error::MissingKey), "idle words");
    Check(!job.Start("", key, Style::APA7) && !job.Start(std::string(kSourceLimit + 1, 'a'), key, Style::APA7) && job.State() == Phase::Idle, "source limit");
    Check(!job.Start("v", "", Style::APA7) && job.State() == Phase::Failed && job.LastError() == Error::MissingKey, "missing key");
    const auto query = job.Start("睡眠不足会降低记忆力", key, Style::APA7);
    Check(query && query->ticket.step == Step::Query && query->prompt == QueryPrompt("睡眠不足会降低记忆力") && job.Status(false, true) == "正在提取检索词", "query step");
    Check(!job.SearchDone(query->ticket, 200, found) && job.State() == Phase::Running, "search answer in the query step");
    const auto search = job.Answer(query->ticket, {"sleep memory"});
    Check(search && search->request && search->request->body == R"({"query":"sleep memory","limit":8})" && job.Status(false, true) == "正在检索 Minicod 论文", "search step");
    Check(!job.Answer(query->ticket, {"again"}) && job.Current(search->ticket), "an answer counts once");
    const auto rewrite = job.SearchDone(search->ticket, 200, found);
    Check(rewrite && rewrite->prompt.find("EVIDENCE_JSON") != std::string::npos && job.Status(false, true) == "正在核对摘要并写入夹注", "rewrite step");
    job.SourceChanged("睡眠不足会降低记忆力");
    Check(!job.Answer(rewrite->ticket, {"睡眠不足可能损害记忆[[1]]。"}) && job.State() == Phase::Ready, "result");
    Check(job.Result()->body == "睡眠不足可能损害记忆(Smith, 2022)。" && job.Result()->Combined().find("\n参考文献：Smith, J.. (2022). Sleep. stc:1") != std::string::npos, "sections");
    Check(job.Status(false, true) == "正文与参考文献可分别复制", "ready words");
    const auto generation = job.Generation();
    job.SourceChanged("别的");
    Check(job.State() == Phase::Idle && !job.Result() && job.Generation() != generation, "edited source keeps an old result");

    const auto old = job.Start("a", key, Style::IEEE), fresh = job.Start("b", key, Style::IEEE);
    Check(!job.Answer(old->ticket, {"late"}) && job.Current(fresh->ticket), "late answer reached a newer job");
    job.AnswerFailed(old->ticket, "late");
    Check(job.State() == Phase::Running, "late failure reached a newer job");
    job.AnswerFailed(fresh->ticket, "请先登录");
    Check(job.State() == Phase::Failed && job.Status(false, true) == "请先登录", "connector message");
    auto next = job.Start("b", key, Style::IEEE);
    Check(!job.Answer(next->ticket, {"{}"}) && job.LastError() == Error::InvalidSearchQuery, "bad query");
    next = job.Start("b", key, Style::IEEE); next = job.Answer(next->ticket, {"q"});
    job.SearchFailed(next->ticket);
    Check(job.LastError() == Error::ServiceUnavailable, "no network");
    next = job.Start("b", key, Style::IEEE); next = job.Answer(next->ticket, {"q"}); next = job.SearchDone(next->ticket, 200, found);
    job.Answer(next->ticket, {"made up[[2]]"});
    Check(job.LastError() == Error::InvalidGeneratedCitation && !job.Result(), "invented citation accepted");
    next = job.Start(std::string(kSourceLimit, '\x01'), key, Style::IEEE);
    Check(!next && job.LastError() == Error::InvalidGeneratedCitation, "prompt limit");
}
}
int main(int argc, char** argv) {
    try {
        std::ifstream file(argc > 1 ? argv[1] : "fixtures/reference_mac.json");
        Check(file.good(), "fixture missing");
        Replay(Json::parse(file)); Limits(); Steps();
    } catch (const std::exception& error) { std::cerr << "FAILED: " << error.what() << "\n"; return 1; }
    std::cout << "Reference: Mac searches, prompts, six citation styles, limits and steps passed\n";
}
