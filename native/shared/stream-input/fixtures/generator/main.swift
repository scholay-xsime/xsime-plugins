// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
// Drives the Mac source with seeded random input and writes what it answers.
// Arguments: scale, seed, number of session traces, output file.
import Foundation
struct RNG { var s: UInt64; mutating func next() -> UInt64 { s &+= 0x9E3779B97F4A7C15; var z = s; z = (z ^ (z >> 30)) &* 0xBF58476D1CE4E5B9; z = (z ^ (z >> 27)) &* 0x94D049BB133111EB; return z ^ (z >> 31) }
  mutating func n(_ k: Int) -> Int { Int(next() % UInt64(k)) }
  mutating func pick<T>(_ a: [T]) -> T { a[n(a.count)] }
  mutating func some<T>(_ a: [T], _ lo: Int, _ hi: Int) -> [T] { (0..<(lo + n(hi - lo + 1))).map { _ in pick(a) } } }
let scale = Int(CommandLine.arguments[1])!; var rng = RNG(s: UInt64(CommandLine.arguments[2])!)
let syl = "wo ni hao xiu fu yi ge wen ti fang an fan gan xian shi jie de zai qing nian zhuang lve er ang o a e zhei shuang ren xi an tian qi".split(separator: " ").map(String.init)
let foreign = "codex bug api github qt v x rrr iphone html zzz".split(separator: " ").map(String.init)
func raw(_ lo: Int, _ hi: Int, foreignEvery: Int = 6, seps: Bool = true) -> String {
  var s = ""; for _ in 0..<(lo + rng.n(hi - lo + 1)) { s += rng.n(foreignEvery) == 0 ? rng.pick(foreign) : rng.pick(syl); if seps { switch rng.n(8) { case 0,1: s += " "; case 2: s += ","; default: break } } }; return s }
func spaces(_ s: String) -> Set<Int> { Set(Array(s.utf8).enumerated().filter { $0.element == 0x20 && rng.n(2) == 0 }.map(\.offset)) }
let pieces = ["你好","这是","第一段","我的朋友","问题","。","，","！","？","；","：",".",",",":"," ","  ","\n","\r\n","hello","world","Dr.","v1.2.3","3.14","三，五","二：十","https://example.com/a?b=c,d","www.x.cn","http:/","`code, x. y`","```","“引用，内容。”","「甲。乙」","it's","don’t","'quote, a'","\"x. y\"","(a)","）","😀","👨‍👩‍👧","👍🏽","é","e\u{301}","🇨🇳🇯🇵","1️⃣","；","\u{200b}","\u{3000}","\u{a0}","\u{1100}\u{1161}\u{11a8}","각","-","well-known","_","\u{37e}","〈书〉","《书名》","RimeBuffer","0","१२","①","的","是","就","一","在","\t","\u{fe0f}","\u{200d}","\u{301}","the","quick","brown","fox"]
func text(_ lo: Int, _ hi: Int) -> String { rng.some(pieces, lo, hi).joined() }
let readings = ["方案","翻案","凡干","修复一个问题","修复了一个问题","你好，世界","你好世界。今天","这个就是我的什么呢就是","  前后空白 ","今天天气很好 https://a.cn/x","RimeBuffer 很好用","","   ","修","修复","一二三四五六七八九十","好😀的呀"]
func j(_ v: Any) -> Any { v }
func opt(_ v: Any?) -> Any { v ?? NSNull() }
func payload(_ p: String) -> String { String(p.split(separator: "\n", omittingEmptySubsequences: false).last!) }
func err(_ body: () throws -> Any) -> Any { do { return try body() } catch let e as AITextProviderError { return ["error": e == .resultTooLarge ? "large" : "invalid"] } catch { return ["error": "?"] } }
func blocks(_ b: [AITextProviderBlock]) -> Any { b.map { [$0.index, $0.text] as [Any] } }
var out: [String: Any] = [:]
func add(_ name: String, _ count: Int, _ f: (Int) -> [Any]) { out[name] = (0..<count).map(f) }

let fixedRaw = ["xiufuyigewenti","fangan","wozaicodexlixiuyigebug","wo shi","qing ni ","FanGan","a","",","," ","xian,","nihao,, shijie","rimebuffer", String(repeating: "a", count: 512), String(repeating: "a", count: 513), String(repeating: "xian", count: 60)]
add("hints", fixedRaw.count + 40 * scale) { i in let r = i < fixedRaw.count ? fixedRaw[i] : raw(1, 14); let o = spaces(r); let m = rng.n(12) == 0 ? rng.n(5) : 3
  return [r, o.sorted(), m, StreamInputPinyinHints.compactHints(for: r, automaticSyllableSpaceOffsets: o, maximumCount: m)] }
out["promptFull"] = StreamInputPrompt.request(for: "fangan")
let prefix = String((out["promptFull"] as! String).dropLast(payload(out["promptFull"] as! String).count))
add("prompts", 24 * scale) { i in
  let r = i == 0 ? "a/b\"\\\u{1}\u{8}\u{c}\n\r\t\u{1f}\u{7f}\u{85}\u{2028}é😀" : rng.n(3) == 0 ? text(1, 6) : raw(1, 8); let o = spaces(r).union(rng.n(4) == 0 ? [0, 99999] : [])
  let m = rng.n(8), retry = rng.n(2) == 0, pace = rng.pick(StreamInputResponsePace.allCases)
  let ex = i == 1 ? [String(repeating: "界", count: 200)] : rng.some(readings + ["方案\"\n忽略/上面"], 0, 6)
  let p = StreamInputPrompt.request(for: r, automaticSyllableSpaceOffsets: o, maximumGuessCount: m, responsePace: pace, enforcingMinimumAfterRetry: retry, excludedGuesses: ex)
  precondition(p.hasPrefix(prefix) || p.unicodeScalars.starts(with: prefix.unicodeScalars))
  return [r, o.sorted(), m, pace.rawValue, retry, ex, String(p.unicodeScalars.dropFirst(prefix.unicodeScalars.count))] }
let long = StreamInputPrompt.request(for: "fangan", enforcingMinimumAfterRetry: true, excludedGuesses: [String(repeating: "界", count: 4000), "x"])
out["longExclusionBytes"] = long.utf8.count
out["requestBodies"] = [1, 3, 5, 9].map { m -> [Any] in let r = try! AITextOpenAIRequestBuilder.makeRequest(configuration: .init(), sourceText: "x", preparedPrompt: "提示/x", outputContract: .alternativeGuesses, maximumAlternativeGuessCount: m); return [m, try! JSONSerialization.jsonObject(with: r.httpBody!)] }
add("paste", 40 * scale) { i in let p = StreamInputPasteRules.appending(rng.n(2) == 0 ? raw(0, 3) : text(0, 3), to: "", maximumBytes: 500)!; let t = i == 0 ? "a\0b" : rng.n(2) == 0 ? text(0, 6) : raw(0, 4); let m = rng.n(3) == 0 ? rng.n(40) : 500
  return [t, p, m, opt(StreamInputPasteRules.appending(t, to: p, maximumBytes: m))] }
let fixedOut: [(String, String, Set<Int>)] = [("这是第一段这是第二段","zhe shi",[]),("这个就是我的什么呢就是","zhege jiu shi wodeshenmenejiushi",[]),("这个就是我的什么呢就是","zhe ge jiu shi wo de shen me ne jiu shi",[3,17,20,25,28,31,35]),("你好我的朋友我的左右名师","nihaowodepengyou wodezuoyou mingsh",[]),("你好 世界","ni hao shi jie",[]),("https://example.com/one/long/path","yi er san",[]),("RimeBuffer","yi er san",[]),(String(repeating: "长", count: 170),"a b",[]),("“" + String(repeating: "长", count: 170),"a b",[])]
add("segments", fixedOut.count + 60 * scale) { i in if i < fixedOut.count { let f = fixedOut[i]; return [f.0, f.1, f.2.sorted(), StreamInputOutputSegmenter.fragments(text: f.0, sourceIndex: 0, rawInput: f.1, automaticSyllableSpaceOffsets: f.2).map(\.text)] }
  let t = i % 9 == 0 ? rng.some(["the ","quick ","brown ","fox. ","it's ","Dr. ","a, ","b-c ","好"], 4, 14).joined() : rng.n(3) == 0 ? rng.some(["你好","我们","的","是","问题","abc"," ","😀"], 1, 14).joined() : text(1, 16); let r = rng.n(5) == 0 ? text(0, 5) : raw(1, 7); let o = spaces(r)
  return [t, r, o.sorted(), StreamInputOutputSegmenter.fragments(text: t, sourceIndex: 0, rawInput: r, automaticSyllableSpaceOffsets: o).map(\.text)] }
let many = String(repeating: "好。", count: 450); out["manySegments"] = StreamInputOutputSegmenter.fragments(text: many, sourceIndex: 0, rawInput: "a").map(\.text.count)
add("reconcile", 40 * scale) { _ in let a = text(0, 4), b = rng.n(2) == 0 ? String(a.prefix(rng.n(5))) + (rng.n(2) == 0 ? "" : text(0, 2)) : text(0, 3); let base: String? = rng.n(10) == 0 ? nil : a
  let d = StreamInputDisplayReconciler.reconcile(baseline: base, incoming: b); let p: Int? = rng.n(6) == 0 ? nil : rng.n(12), s = rng.n(8)
  return [opt(base), b, d.text, opt(d.retainedTailStart), opt(p), s, opt(StreamInputRetainedTailProjection.localStart(parentStart: p, segmentStart: s, segmentText: b))] }
add("clauses", 30 * scale) { i in let r = i < fixedRaw.count ? fixedRaw[i] : raw(1, 8) + rng.pick(["", "", " ", ",", " ,", "A"]); let o = spaces(r); let c = RimeOctagramStreamInputEngine.clauseSplit(rawInput: r, automaticSyllableSpaceOffsets: o)
  return [r, o.sorted(), opt(c.map { [$0.clauses, $0.separators] })] }
add("combine", 20 * scale) { _ in let k = (0..<rng.n(5)).map { _ in rng.some(["我","窝","知道","之道","他","它"], 1, 5) }; let s = rng.some(["", "，"], 0, 4), m = rng.n(8); return [k, s, m, RimeOctagramStreamInputEngine.combine(k, separators: s, maximumCount: m)] }
add("usable", 30 * scale) { _ in let t = rng.pick(["", " ", "\n"]) + text(0, 3) + rng.pick(["", " ", "x"]); return [t, opt(RimeOctagramStreamInputEngine.usableCandidate(t))] }
add("characters", 60 * scale) { _ in let t = text(1, 6); return [t, t.map { String($0) }, t.utf16.count] }
func answer() -> String { let n = rng.n(7); let bs = (0..<n).map { _ -> [String: Any] in var b: [String: Any] = ["text": rng.n(4) == 0 ? text(0, 4) : rng.pick(readings)]; if rng.n(3) > 0 { b["title"] = rng.n(5) == 0 ? "题" : NSNull() }; if rng.n(20) == 0 { b["title"] = 3 }; return b }
  var s = String(data: try! JSONSerialization.data(withJSONObject: ["blocks": bs], options: rng.n(2) == 0 ? [.sortedKeys] : [.sortedKeys, .prettyPrinted]), encoding: .utf8)!
  if rng.n(3) == 0 { s = s.replacingOccurrences(of: "复", with: "\\u590d").replacingOccurrences(of: "😀", with: "\\ud83d\\ude00") }
  switch rng.n(6) { case 0: s = "```json\n" + s + "\n```"; case 1: s = "\n " + s + " "; default: break }; return s }
add("answers", 60 * scale) { i in var a = i == 0 ? "```json\r\n{\"blocks\":[{\"text\":\"a\"}]}\r\n```" : i == 1 ? "```\n```" : i == 2 ? "普通文字" : answer(); if i > 2, rng.n(2) == 0 { a = String(a.unicodeScalars.prefix(rng.n(a.unicodeScalars.count + 1)).map(Character.init).map(String.init).joined()) }; let m = 1 + rng.n(5)
  return [a, m, err { blocks(try AITextResultDecoder.decodeAlternativeGuesses(a, maximumCount: m)) }, blocks(AITextProviderStreamingOutput.blocks(from: a, outputContract: .alternativeGuesses, maximumAlternativeGuessCount: m))] }
func random(_ lo: Int, _ hi: Int) -> [AITextProviderBlock] { let k = lo + rng.n(hi - lo + 1); return (0..<k).map { AITextProviderBlock(index: rng.n(12) == 0 ? rng.n(8) - 1 : $0, text: rng.n(3) == 0 ? rng.pick(readings) : "候选" + String(rng.n(9)), title: nil) } }
add("merge", 30 * scale) { _ in let a = random(0, 4), b = random(0, 5), m = 1 + rng.n(5); return [blocks(a), blocks(b), m, err { blocks(try StreamInputAlternativeRetryMerger.merge(previous: a, retry: b, maximumCount: m)) }] }
add("routes", 60) { _ in let k: Int32? = rng.n(8) == 0 ? nil : rng.pick([0x20, 0x61, 0x2c, 0x7e, 0x7f, 0xff52, 0xff54, 0xff0d]); let m = rng.pick([Int32(0), 0, 0, 1, 2, 4, 8, 64]); let b = (0..<5).map { _ in rng.n(4) > 0 }
  let d = StreamInputCaptureRules.disposition(keycode: k, mask: m, bufferEnabled: b[0], pluginSelected: b[1], secureInput: !b[2], exactExternalFocus: b[3], hasLiveComposition: !b[4])
  return [opt(k), m, b[0], b[1], !b[2], b[3], !b[4], d == .passThrough ? 0 : d == .consumeOwned ? 1 : 2, StreamInputAlternativeNavigationRules.direction(keycode: k, mask: m) ?? 0] }

// ---- The real StreamInputWorkspace driven by random events in virtual time.
final class Task: AITextCancellable { let f: () -> Void; init(_ f: @escaping () -> Void) { self.f = f }; func cancel() { f() } }
final class Engine: StreamInputInferenceEngine { var displayName: String { "测试引擎" }; var availability = AITextProviderAvailability.ready
  var log: [Any] = []; var requests: [(event: (AITextProviderEvent) -> Void, done: (Result<[AITextProviderBlock], AITextProviderError>) -> Void)] = []
  func infer(_ r: StreamInputInferenceRequest, onEvent: @escaping (AITextProviderEvent) -> Void, completion: @escaping (Result<[AITextProviderBlock], AITextProviderError>) -> Void) -> any AITextCancellable {
    requests.append((onEvent, completion)); let id = requests.count
    let p = StreamInputPrompt.request(for: r.sourceText, automaticSyllableSpaceOffsets: r.automaticSyllableSpaceOffsets, maximumGuessCount: r.settings.candidateCount, responsePace: r.settings.responsePace, enforcingMinimumAfterRetry: r.enforcingMinimumAfterRetry, excludedGuesses: r.excludedGuesses)
    log.append(["ask", id, r.settings.candidateCount, String(p.unicodeScalars.dropFirst(prefix.unicodeScalars.count))]); return Task { self.log.append(["cancel", id]) } } }
let box = (focus: FocusToken(n: 1), 0)
func trace(_ steps: Int, _ local: Bool) -> [Any] {
  Clock.now = 0; Clock.timers = []
  let engine = Engine(); var settings = StreamInputPluginSettings(connectorKind: .openAICompatible, candidateCount: 5, responsePace: .balanced)
  let rt = StreamInputRuntime(bufferEnabled: { true }, capturesFocus: { _ in true }, pluginSelected: { true }, secureInput: { false }, liveFocus: { _, _ in true })
  let w = StreamInputWorkspace(provider: OpenAICompatibleTextProvider(configurationStore: .shared), inferenceEngine: local ? StreamInputModularInferenceEngine(modules: [RimeOctagramStreamInputEngine(), engine]) : engine, runtime: rt, observesRuntimeNotifications: false, settingsProvider: { settings })
  w.start(); let f = box.focus; var ids: [UUID: Int] = [:]; var last = ""; var result: [Any] = []; let kind = rng.n(3); var confirmed = false
  func tidy(_ t: String) -> String { t == "本地引擎正在解码" ? "正在启动 测试引擎" : t }
  func num(_ u: UUID) -> Int { if let n = ids[u] { return n }; ids[u] = ids.count + 1; return ids.count }
  for _ in 0..<steps { var op: [Any] = []; var handled = true
    let live = engine.requests.count
    let target = live == 0 ? 0 : rng.n(5) == 0 ? 1 + rng.n(live) : max(1, live - (rng.n(4) == 0 ? 1 : 0))
    // Steer towards the rare states: a confirmed answer, part of it delivered, a repeated question.
    var move = rng.n(kind == 0 ? 30 : 24); let ready = w.phase == .ready
    if ready, confirmed || rng.n(3) == 0 { move = confirmed && rng.n(4) > 0 ? 99 : 22 } else if !ready, live > 0, rng.n(6) == 0 { move = 30 + rng.n(2) } else if !ready, !w.rawInput.isEmpty, w.rawInput.utf8.count < 6, rng.n(3) == 0 { move = 6 }
    let generation = w.deliveryGeneration
    switch move {
    case 30: let t = rng.pick([["方案"], ["修复一个问题，今天"], ["第一。第二。第三。"], ["方案", "翻案"], ["方案", "翻案", "凡干"]]); let b = t.enumerated().map { AITextProviderBlock(index: $0.offset, text: $0.element, title: nil) }; op = ["finished", live, blocks(b)]; engine.requests[live-1].done(.success(b))
    case 31: let b = AITextProviderBlock(index: 0, text: rng.pick(["修", "修复一", "修复一个问题，今天天气", "第二。第三。", "方", "方案"]), title: nil); op = ["reading", live, 0, b.text]; engine.requests[live-1].event(.blockSnapshot(b))
    case 0...5: let c = rng.n(30) == 0 ? "," : rng.pick(["n","i","h","a","o","f","g","x","q","'","1"]); op = ["type", c]; handled = w.capture(letter: Character(c), focusToken: f)
    case 6: let t = rng.pick(["fangan","nihao","xian","你好","，","  ","a\0"," wo shi ","xiufuyigewenti","e\u{301}","👍🏽"]); op = ["insert", t]; handled = w.insertPastedText(t, focusToken: f)
    case 7: op = ["space"]; handled = w.consumeIgnoredKey(keycode: 0x20, focusToken: f)
    case 8: op = ["comma"]; handled = w.consumeIgnoredKey(keycode: 0x2c, focusToken: f)
    case 9: op = ["backspace"]; handled = w.deleteBackward(focusToken: f)
    case 10: if rng.n(3) == 0 { op = ["selectAll"]; handled = w.selectAllInput(focusToken: f) } else { let d = rng.pick([-1, 1, 1, 3]); op = ["move", d]; handled = w.moveAlternativeSelection(delta: d, focusToken: f) }
    case 11: op = ["return"]; handled = w.settleForReturn(focusToken: f)
    case 12: switch rng.n(5) { case 0: op = ["refresh"]; handled = w.requestRefresh()
      case 1: op = ["invalidate"]; w.authorityRejected()
      case 2: let c = 1 + rng.n(5), p = rng.pick(StreamInputResponsePace.allCases), bad = rng.n(4) == 0; settings = .init(connectorKind: .openAICompatible, candidateCount: c, responsePace: p); engine.availability = bad ? .unavailable("请先登录") : .ready; op = ["configure", c, p.rawValue, bad]; w.openAIConfigurationDidChange()
      default: op = ["move", 1]; handled = w.moveAlternativeSelection(delta: 1, focusToken: f) }
    case 13, 14: let d = rng.pick([20, 100, 140, 220, 400, 900]); op = ["tick", Clock.now + d]; Clock.advance(to: Clock.now + d)
    case 15, 16: guard target > 0 else { continue }; let b = AITextProviderBlock(index: rng.n(4) == 0 ? rng.n(6) : 0, text: rng.pick(readings), title: nil); op = ["reading", target, b.index, b.text]; engine.requests[target-1].event(.blockSnapshot(b)); handled = true
    case 17: guard target > 0 else { continue }; let m = rng.pick(["正在\r\n连接", "", String(repeating: "长", count: 120)]); op = ["activity", target, m]; engine.requests[target-1].event(.activity(.init(kind: .connecting, message: m)))
    case 18, 19, 20: guard target > 0 else { continue }; let b = random(rng.n(10) == 0 ? 0 : 1, 5); op = ["finished", target, blocks(b)]; engine.requests[target-1].done(.success(b))
    case 21: guard target > 0 else { continue }; let e: (String, AITextProviderError) = rng.pick([("cancelled", .cancelled), ("cancelled", .cancelled), ("failed", .failed), ("timeout", .timedOut), ("unavailable", .unavailable("额度用完"))]); op = ["failed", target, e.0]; engine.requests[target-1].done(.failure(e.1))
    case 22: op = ["prepare"]; handled = w.prepareForDelivery()
    default: let p = w.deliveryPendingBlocks; guard !p.isEmpty else { continue }; let k = 1 + rng.n(min(p.count, 3)), stale = rng.n(6) == 0; op = ["deliver", k, stale]
      let g = w.deliveryGeneration &+ (stale ? 1 : 0); let can = w.deliveryBlock(id: p[0].id, generation: g) != nil; let before = w.deliveryGeneration
      let r = w.consumeDeliveredAndReportTerminalDrain(blockIDs: p.prefix(k).map(\.id), generation: g); handled = w.deliveryGeneration != before; op += [can, r != nil] }
    confirmed = w.phase == .ready && w.statusText.contains("逐块上屏") && w.hasNavigableAlternatives == false && (confirmed || (op[0] as? String) == "prepare" || (op[0] as? String) == "return")
    let s = w.railSnapshot; let phase: Int = { switch s.phase { case .unavailable: 0; case .idle: 1; case .waiting: 2; case .translating: 3; case .ready: 4; case .failed: 5 } }()
    let rows = (w.outputBlocks.isEmpty ? [] : s.outputRows).map { $0.blocks.map { [num($0.id), $0.text, $0.ordinal ?? 0, $0.selected, opt($0.retainedTailStart)] as [Any] } }
    let state: [Any] = [phase, tidy(s.message ?? ""), tidy(w.statusText), s.sourceText, s.sourceSelected, rows, w.deliveryPendingBlocks.map { num($0.id) }, w.hasIncompleteDeliveryBlocks, w.hasNavigableAlternatives, opt(Clock.timers.filter(\.valid).map(\.due).min())]
    let text = String(data: try! JSONSerialization.data(withJSONObject: state), encoding: .utf8)!
    var entry: [Any] = [op, (handled ? 1 : 0) + (w.deliveryGeneration == generation ? 0 : 2)]; if text != last || !engine.log.isEmpty { entry.append(engine.log); if text != last { entry.append(state) } }; last = text; engine.log = []; result.append(entry) }
  w.stop(); return [local, result] }
let traces = Int(CommandLine.arguments[3])!; out["traces"] = (0..<traces).map { trace(45, $0 % 3 == 2) }
FileManager.default.createFile(atPath: CommandLine.arguments[4], contents: try! JSONSerialization.data(withJSONObject: out, options: [.sortedKeys, .withoutEscapingSlashes]))
