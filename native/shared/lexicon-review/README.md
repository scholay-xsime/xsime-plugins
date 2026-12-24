# 词库学习: portable core

The rules of `builtin.lexicon-review` for Windows and Linux: what Rime learned per day, deletion with undo, optional 1–5 scoring, import and export. Ported from `native/macos/LearnedWords*.swift`, `LexiconReviewPlugin.swift` and the host's `UserLexiconService.swift`. No file access, clock, network, window or Rime session inside.

## What the platform supplies

- librime's export, import and snapshot restore for one dictionary, with all sessions closed around them. Dictionary names come from the platform and must be its own; the core only checks that a name is one plain folder name and refuses a deletion round that belongs to another dictionary.
- The `lexicon-review` folder in the user's data folder. Paths in `FileWrite` are relative to it. Write in the given order, each file atomically, files 0600 and folders 0700 (or the Windows equivalent), and follow no links.
- Time in seconds since 1970, the local calendar day, a function from seconds to local time, and four random hex digits per deletion. Take new digits if the backup name exists.
- A comparison for lists in the person's language (the Mac uses `localizedStandardCompare`). Without one, words are ordered by code point.
- Storage for the switches (daily record and scoring are both off at first) and the connector that scores. If words do not go through Codex to OpenAI, pass a `text::Service`, so that the confirmation tells the truth.

## Order of work

- Daily record: check `CaptureDue` every 30 minutes, first after 2 minutes; export, `CaptureDay`, write. A damaged day file stops the capture and is not replaced.
- Deletion: export, `PlanDeletion`, write the backup, import `import_text`, export, `FinishDeletion`, write, remove what `BackupsToRemove` names. A row with the count -1 becomes a tombstone that keeps the size of the old count. Exports leave tombstones out.
- Undo: `PlanUndo`, import, export, `FinishUndo`, write. Importing the old count restores it exactly; a word typed again since keeps its higher count.
- Scoring: `ScoringCandidates`, confirmation, `ScoringRound`. Only words are sent. Each batch is saved before the next one is sent.

## Files

Same names and bytes as on the Mac: `<dictionary>/state.tsv`, `days/<day>.json`, `deletions/<id>.json`, `backups/<id>.tsv`, `scores.json`.

## Differences from the Mac

- Text is compared byte by byte, not by canonical equivalence.
- Words that tie in a sort are ordered by code; on the Mac their order changes from run to run.
- Character counts follow Swift except for Indic conjuncts and prepended marks. As on the Mac, "contains a number" includes 一, 两, 百, 万 and the like, so 一下 is not sent while that rule is on.
- Undo refuses a round file with rows librime would read differently (tab, line break, leading `#`, count below 1).
- A keycap `#️⃣` at the start of a line counts as a comment, as in librime. Hexadecimal weights are refused on import.

## Tests

`lexicon_core_tests fixtures/mac.json`. The fixture was recorded by compiling the unchanged Swift files with a small driver and a stand-in for librime. The test replays it: every file byte for byte, import texts, results, errors, sections, rows, sort orders and buttons. `lexicon_unicode.hpp` was generated from the same Swift runtime.
