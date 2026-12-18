import Foundation
import CRimeBridge

func runSentenceTypingSmoke() -> Bool {
    func fail(_ message: String) -> Bool {
        print("FAILED: sentence-typing-smoke: \(message)")
        return false
    }
    func type(_ keys: String, into sentence: SentenceTypingSession) -> Bool {
        keys.allSatisfy { sentence.append(String($0)) }
    }
    let action = SentenceTypingKeyAction.forKey
    guard action(RimeKey.tab, 0, false, false) == .pass,
          action(RimeKey.tab, 0, true, false) == .move(1),
          action(RimeKey.tab, RimeKey.shiftMask, true, true) == .move(-1),
          action(RimeKey.left, 0, true, true) == .move(-1),
          action(RimeKey.down, 0, true, false) == .move(1),
          action(0x2d, 0, true, true) == .page(-1),
          action(0x3d, 0, true, true) == .page(1),
          action(RimeKey.pageDown, 0, true, true) == .page(1),
          action(0x32, 0, true, true) == .replace(1),
          action(0x32, 0, true, false) == .settleAndPass,
          action(RimeKey.space, 0, true, false) == .submit,
          action(RimeKey.return, 0, true, false) == .submit,
          action(RimeKey.escape, 0, true, true) == .cancel else {
        return fail("sentence selection, submission, or cancellation key routing")
    }

    // The host routes nothing to sentence drafts unless the extension is on.
    let bridge = SentenceCompositionBridge.shared
    let plugin = SentenceTypingInternalPlugin()
    guard !bridge.isActive, !bridge.supports(schemaID: "rime_ice") else {
        return fail("bridge active before the extension started")
    }
    plugin.start()
    guard bridge.isActive, bridge.supports(schemaID: "rime_ice"), !bridge.supports(schemaID: "wubi86"),
          plugin.descriptor.capabilities.contains(.sentenceComposition) else {
        return fail("extension start must register the sentence provider")
    }
    plugin.stop()
    guard !bridge.isActive, !bridge.supports(schemaID: "rime_ice") else {
        return fail("extension stop must withdraw the sentence provider")
    }

    let engine = RimeEngine()
    guard engine.start(), engine.isHealthy,
          let sentence = SentenceTypingSession(engine: engine, schemaID: "rime_ice") else {
        return fail("start bundled full-pinyin decoder: \(engine.lastError())")
    }
    let input = "jintiantianqihenhaowomenyiqiqugongyuan"
    let expected = "今天天气很好我们一起去公园"
    guard type(input, into: sentence), sentence.preview == expected else {
        return fail("full-pinyin blind preview, got \(sentence.preview)")
    }
    guard sentence.moveFocus(1), sentence.moveFocus(1),
          sentence.focusedRange == NSRange(location: 1, length: 1),
          sentence.candidates.first == "天", sentence.candidates.count > 1 else {
        return fail("interior 天 and its alternatives")
    }
    let frozen = "今" + sentence.candidates[1]
    guard sentence.selectCandidate(at: 1), sentence.preview.hasPrefix(frozen),
          type("ma", into: sentence), sentence.preview.hasPrefix(frozen),
          sentence.preview.count == expected.count + 1,
          sentence.moveFocus(-1), sentence.focusedRange?.location == expected.count else {
        return fail("editing an interior syllable must preserve it when more keys arrive")
    }
    sentence.reset()
    guard sentence.raw.isEmpty, sentence.preview.isEmpty, sentence.candidates.isEmpty,
          sentence.focusedRange == nil, !sentence.backspace() else {
        return fail("reset left pending text, candidates, or focus")
    }
    guard type("zhangwei", into: sentence), sentence.moveFocus(-1),
          sentence.candidatePageCount > 1, !sentence.candidates.contains("薇") else {
        return fail("first page for wei")
    }
    for page in 1..<sentence.candidatePageCount {
        guard sentence.moveCandidatePage(1), sentence.candidatePage == page else {
            return fail("advance to homophone page \(page + 1)")
        }
        if sentence.candidates.contains("薇") { break }
    }
    guard sentence.candidatePage > 0, let index = sentence.candidates.firstIndex(of: "薇"),
          sentence.selectCandidate(at: index), sentence.preview == "张薇",
          type("laile", into: sentence), sentence.preview == "张薇来了" else {
        return fail("later-page 薇 selection or frozen name after more keys")
    }
    sentence.reset()

    for (schema, keys) in [("double_pinyin", "nihk"), ("double_pinyin_flypy", "nihc")] {
        guard let double = SentenceTypingSession(engine: engine, schemaID: schema),
              type(keys, into: double), double.preview == "你好",
              double.moveFocus(-1), double.candidates.first == "好",
              double.focusedRange == NSRange(location: 1, length: 1) else {
            return fail("\(schema) decode and last-syllable mapping")
        }
    }
    guard SentenceTypingSession(engine: engine, schemaID: "wubi86") == nil,
          type("nihaox", into: sentence), sentence.raw == "nihaox",
          sentence.preview == "你好像" else {
        return fail("unsupported schema or loss of a dangling spelling")
    }
    let raw = SentenceTypingSession(schemaID: "rime_ice") { _, _ in nil }
    guard type("ni'hao", into: raw), raw.preview == "ni'hao", !raw.moveFocus(1),
          !raw.append("!"), raw.backspace(), raw.preview == "ni'ha" else {
        return fail("an unavailable decoder must preserve every raw key")
    }

    let probe = engine.createSession()
    guard probe != 0 else { return fail("create independent bridge probe") }
    defer { engine.destroySession(probe) }
    guard engine.selectSchema("rime_ice", session: probe) else { return fail("select probe schema") }
    var tiny = [CChar](repeating: 0, count: 3)
    var spelling = [CChar](repeating: 0, count: 32)
    guard BBRimeDecodeSentence(probe, "nihao", &tiny, 3, 1, &spelling, 32) < 0,
          !engine.getContext(session: probe).active, engine.takeCommit(session: probe) == nil else {
        return fail("reject truncated output without leaving composition or commit")
    }
    print("sentence-typing-smoke: OK (extension register/withdraw, full pinyin, correction, both shuangpin schemas, raw fallback, truncation)")
    return true
}
