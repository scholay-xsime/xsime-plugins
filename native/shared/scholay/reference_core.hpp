// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
//
// "Reference" plug-in: finds papers for a viewpoint and rewrites it as one sentence with
// in-text citations plus a reference list. Port of native/macos/ScholayPlugin.swift.
// The caller supplies: the HTTPS transport, the AI connector (and the split of its answer
// into blocks, e.g. rimes::openai::LogicalBlocks), key storage, and the Buffer text.
#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rimes::reference {
inline constexpr char kPluginID[] = "builtin.scholay";
inline constexpr char kKeyFieldID[] = "minicodAPIKey";
inline constexpr std::size_t kMaximumKeyBytes = 67, kSearchLimit = 8, kEvidenceLimit = 4,
                             kResponseLimit = 2'000'000, kSourceLimit = 256 * 1024, kPromptLimit = 1024 * 1024,
                             kQueryCharacters = 120, kAbstractCharacters = 1'500, kBodyLimit = 12'000,
                             kOutputLimit = 20'000;
inline constexpr int kSearchTimeoutSeconds = 25;

enum class Error {
    MissingKey, UnavailableProvider, InvalidSearchQuery, InvalidResponse, NoEvidence, InvalidGeneratedCitation,
    Unauthorized, RejectedSearch, QuotaExhausted, RateLimited, ServiceUnavailable
};
// The Mac's sentence for people. UnavailableProvider carries the connector's own message instead.
std::string Message(Error error);
struct Failure : std::runtime_error {
    Error code;
    explicit Failure(Error value) : std::runtime_error(Message(value)), code(value) {}
};

enum class Style { GBT7714, APA7, MLA9, ChicagoAuthorDate, Vancouver, IEEE };
const std::vector<Style>& Styles();            // toolbar order
std::string StyleID(Style style);              // stored value, same as on the Mac
std::string StyleTitle(Style style);
Style ParseStyle(std::string_view identifier); // unknown -> GB/T 7714

// Empty is allowed (no key yet). Otherwise a sentence that says what is wrong.
std::optional<std::string> KeyProblem(std::string_view key);

struct Paper {
    std::string id, source, title;
    std::optional<std::string> abstract;
    std::optional<std::int64_t> year;
    std::optional<std::string> venue, doi, url;
    std::vector<std::string> authors;
    bool HasUsableEvidence() const;
    bool operator==(const Paper& other) const;
};

// Contains the key. Log only Description(). Do not follow a redirect to another host with it,
// do not cache, and stop reading the answer after maximum_response + 1 bytes.
struct HttpRequest {
    std::string method, scheme, host, path, body;
    std::vector<std::pair<std::string, std::string>> headers;
    int timeout_seconds = kSearchTimeoutSeconds;
    std::size_t maximum_response = kResponseLimit;
    std::string URL() const { return scheme + "://" + host + path; }
    std::string Description() const;
};
HttpRequest SearchRequest(std::string_view query, std::string_view key);
// At most four papers that have an abstract. Throws Failure.
std::vector<Paper> ParseSearchResponse(int status, std::string_view body);

std::string QueryPrompt(std::string_view viewpoint);
std::string RewritePrompt(std::string_view viewpoint, const std::vector<Paper>& papers);

struct Sections {
    std::string body, references;
    std::string Combined() const { return body + "\n" + references; } // what is delivered, as one block
};
std::string SearchQuery(const std::vector<std::string>& blocks);
// Every [[n]] must name one of `papers`; citations are renumbered by first appearance.
Sections Render(const std::vector<std::string>& blocks, const std::vector<Paper>& papers, Style style);

// The steps without I/O. Each Next names the work to do and its ticket; an answer whose ticket
// is no longer current is ignored, so a late AI or search answer never reaches a newer job.
enum class Phase { Idle, Running, Ready, Failed };
enum class Step { None, Query, Search, Rewrite };
struct Ticket {
    std::uint64_t generation = 0;
    Step step = Step::None;
};
struct Next {
    Ticket ticket;
    std::string prompt;                 // Query and Rewrite: send to the AI connector
    std::optional<HttpRequest> request; // Search
};
class Job {
public:
    // Source must be non-empty and within kSourceLimit, or nothing starts (nullopt, phase unchanged).
    // A missing key gives phase Failed. Starting again cancels the running job.
    std::optional<Next> Start(std::string viewpoint, std::string key, Style style);
    std::optional<Next> Answer(Ticket ticket, const std::vector<std::string>& blocks);
    void AnswerFailed(Ticket ticket, std::string message); // the connector's message for people
    std::optional<Next> SearchDone(Ticket ticket, int status, std::string_view body);
    void SearchFailed(Ticket ticket);                      // no HTTP answer at all
    // Source edited, settings or plug-in changed, protected mode, Buffer closed, result delivered.
    void Invalidate();
    // Call on every Buffer change; a different text drops the job or result.
    void SourceChanged(std::string_view viewpoint);

    bool Current(Ticket ticket) const;
    Phase State() const { return phase_; }
    std::uint64_t Generation() const { return generation_; }
    const std::optional<Sections>& Result() const { return result_; }
    std::optional<Error> LastError() const { return error_; }
    // One line under the title, the Mac's words.
    std::string Status(bool source_empty, bool key_available) const;
private:
    std::optional<Next> Prompt(Step step, std::string prompt);
    void Fail(Error error, std::string message = {});
    Phase phase_ = Phase::Idle;
    Step step_ = Step::None;
    Style style_ = Style::GBT7714;
    std::uint64_t generation_ = 0;
    std::string source_, key_, message_;
    std::vector<Paper> papers_;
    std::optional<Sections> result_;
    std::optional<Error> error_;
};
} // namespace rimes::reference
