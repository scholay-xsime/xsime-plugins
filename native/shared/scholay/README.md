# Reference core

Portable part of `native/macos/ScholayPlugin.swift`: search request and answer, the two AI prompts, the check that only found papers are cited, six citation styles, and the steps query → search → rewrite as `Job`, without I/O.

The platform supplies HTTPS, private key storage, the AI connector (`shared/openai` gives the blocks), the Buffer text, and calls `Job::SourceChanged` / `Invalidate` when text, settings, plug-in, protection or the Buffer window change. `HttpRequest` contains the key: log only `Description()` and never forward the header to another host. Deliver `Sections::Combined()` as one block; body (正文) and references (文献) can also be copied separately.

`fixtures/reference_mac.json` is written by the Swift source itself (search client behind a mock transport, prompts, formatter). Object keys in the prompts and request are in a fixed order here; the Mac's encoder writes them in a random one.

Known differences:

- "Characters" (120 for the query, 1500 for an abstract) are grapheme clusters approximated without a Unicode library: common combining marks, Hangul, flags, skin tones and ZWJ emoji.
- A key of the wrong form is refused before a request as well as when it is saved.
- A trailing comma in the server's JSON is refused; Swift accepts it.

Test: `g++ -std=c++17 -I<nlohmann> reference_core_tests.cpp reference_core.cpp && ./a.out fixtures/reference_mac.json`
