# 意识流输入: shared core

The person types full pinyin without choosing words; 1 to 5 complete readings come back and one of them is delivered piece by piece. This folder holds the rules of the Mac plug-in in C++17 without I/O, for a Windows or Linux window to be put around. `Session` is the whole plug-in as a state machine; `stream_core.hpp` says what the caller supplies.

- `pinyin_hints.cpp`: syllable readings for the prompt
- `stream_core.cpp`: keys, raw line, prompt, answers, local decode, segments, display
- `semantic_segments.cpp`: `SemanticBlockSegmenter.swift` for one block
- `stream_session.cpp`: `Session`
- `unicode_text.*`, `unicode_tables.hpp`: Swift's notion of a character

Two things differ from what one might expect. On the Mac every printable key goes to Rime first and the text Rime commits enters the raw line (`Session::Insert`); only Space without a composition is taken (`RouteKey`). And today the Mac asks only the AI: `Settings::local_first` turns on the Rime decode before it, which the Mac source keeps as a module but does not use.

## Test

`fixtures/mac.json` is what the Swift source answered: rule by rule, and for random sessions step by step in virtual time. The test replays it and adds limits and malformed input. nlohmann/json must be on the include path.

    g++ -std=c++17 -isystem <json> *.cpp -o test && ./test fixtures/mac.json

After a change in the Swift source, run `fixtures/generator/generate.sh <app checkout>` on a Mac. A larger one-off comparison: `generate.sh <app checkout> 40 99 1500 /tmp/big.json`, then `./test /tmp/big.json`.
