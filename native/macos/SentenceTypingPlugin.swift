import AppKit
import Foundation
import CRimeBridge

// MARK: - Built-in extension: 整句盲打 (builtin.sentence-typing)
//
// The host exposes one extension point, `SentenceCompositionBridge`: while a
// provider is registered, the input controller routes letters to a private
// sentence draft, shows its preview as marked text and its alternatives as
// candidates, and commits the preview through its normal delivery path.
// Everything specific to blind sentence typing — which schemes are supported,
// how keys map to syllables, correction and the hint text — lives here, so
// disabling or removing this plug-in returns typing to the ordinary engine.

final class SentenceTypingExtension: SentenceCompositionProvider {
    static let shared = SentenceTypingExtension()
    static let settingsID = "sentence-typing"
    static let supportedSchemas: [(id: String, name: String)] = [
        ("rime_ice", "雾凇全拼"), ("double_pinyin", "自然码双拼"), ("double_pinyin_flypy", "小鹤双拼"),
    ]

    func supports(schemaID: String) -> Bool { SentenceTypingSession.supports(schemaID: schemaID) }

    func makeDraft(engine: RimeEngine, schemaID: String, sourceSession: UInt64) -> SentenceCompositionDraft? {
        SentenceTypingSession(engine: engine, schemaID: schemaID, sourceSession: sourceSession)
    }

    func hint(for draft: SentenceCompositionDraft) -> String {
        guard let focus = draft.focusedRange, let target = Range(focus, in: draft.preview) else {
            return draft.hasCorrectablePositions ? "Tab 逐字校对 · 空格上屏" : "空格上屏 · Esc 取消"
        }
        let position = draft.preview.distance(from: draft.preview.startIndex, to: target.lowerBound) + 1
        var text = "第\(position)字「\(draft.preview[target])」 · Tab 换位 · 数字替换"
        if draft.candidatePageCount > 1 {
            text += " · −/= 翻页 \(draft.candidatePage + 1)/\(draft.candidatePageCount)"
        }
        return text
    }
}

final class SentenceTypingInternalPlugin: InternalPlugin {
    let descriptor = PluginDescriptor(
        key: PluginKey(domain: .builtIn, rawID: BuiltInPluginID.sentenceTyping),
        wireID: nil,
        name: "整句盲打",
        symbolName: "text.cursor",
        version: "1.0.0",
        summary: "关闭 Buffer 后整句连打拼音，不看候选也能一次上屏；Tab 逐字校对，数字键替换。",
        source: .builtIn,
        capabilities: [.settingsPage, .sentenceComposition],
        settings: PluginSettingsContribution(
            id: SentenceTypingExtension.settingsID,
            title: "整句盲打",
            symbolName: "text.cursor",
            subpages: [PluginSettingsSubpage(id: "usage", title: "用法")]
        ),
        canUninstall: true
    )

    private let provider: SentenceTypingExtension

    init(provider: SentenceTypingExtension = .shared) { self.provider = provider }

    func start() { SentenceCompositionBridge.shared.register(provider) }

    func stop() { SentenceCompositionBridge.shared.unregister(provider) }

    func makeSettingsViewController(subpageID: String) -> NSViewController? {
        SentenceTypingSettingsViewController()
    }
}

/// The plug-in has no options of its own: enabling it in 插件管理 is the switch.
final class SentenceTypingSettingsViewController: NSViewController {
    override func loadView() {
        let column = NSStackView()
        column.orientation = .vertical
        column.alignment = .leading
        column.spacing = 10
        column.edgeInsets = NSEdgeInsets(top: 0, left: 24, bottom: 22, right: 24)
        func paragraph(_ text: String, size: CGFloat = 11, weight: NSFont.Weight = .regular,
                       color: NSColor = RimeUI.textPrimary) -> NSTextField {
            let label = NSTextField(wrappingLabelWithString: text)
            label.font = .systemFont(ofSize: size, weight: weight)
            label.textColor = color
            label.preferredMaxLayoutWidth = 650
            return label
        }
        let schemes = SentenceTypingExtension.supportedSchemas.map(\.name).joined(separator: "、")
        column.addArrangedSubview(paragraph(
            "插件启用后，关闭 Buffer、使用\(schemes)时，可以整句连打拼音，屏幕上直接显示整句结果；停用插件即恢复普通输入。",
            color: RimeUI.textMuted))
        column.addArrangedSubview(paragraph("按键", weight: .semibold))
        for line in [
            "字母连续输入整句，空格或回车上屏，Esc 取消，退格删一个键。",
            "Tab / Shift+Tab（或方向键）定位要改的字，数字键 1–9 替换为候选字。",
            "校对时 − / = 或 PageUp / PageDown 翻页，已改的字会保留，后面继续输入会重新整句解码。",
            "按其他键会先上屏当前整句，再按原样输入该键。",
        ] { column.addArrangedSubview(paragraph("· " + line)) }
        column.addArrangedSubview(paragraph(
            "预览在独立的 Rime 会话里完成，查看候选不会写入学习词库；只有上屏的文字按普通方式交给当前应用。",
            size: 10, color: RimeUI.textMuted))
        view = column
    }
}

/// The host owns marked text and delivery. This object only previews text in
/// a private Rime session. Looking at an alternative never selects or commits
/// it in librime, so speculative queries cannot train the user's dictionary.
final class SentenceTypingSession: SentenceCompositionDraft {

    struct Reading {
        let spelling: String
        let choices: [String]
    }

    private struct Piece {
        let keys: Range<Int>  // Absolute ASCII offsets into the unmodified raw input.
        var text: String
    }

    let schemaID: String
    private(set) var raw = ""
    private(set) var preview = ""
    private static let pageSize = 9
    private var alternatives = [String]()
    private(set) var candidatePage = 0
    var candidatePageCount: Int { (alternatives.count + Self.pageSize - 1) / Self.pageSize }
    var candidates: [String] {
        Array(alternatives.dropFirst(candidatePage * Self.pageSize).prefix(Self.pageSize))
    }
    var hasCorrectablePositions: Bool { !pieces.isEmpty }
    private let syllableChoices: (String) -> [String]
    private var frozen = [Piece]()
    private var pieces = [Piece]()
    private var focus: Int?
    private let decode: (String, Int) -> Reading?

    static func supports(schemaID: String) -> Bool {
        ["rime_ice", "double_pinyin", "double_pinyin_flypy"].contains(schemaID)
    }

    convenience init?(engine: RimeEngine, schemaID: String, sourceSession: UInt64? = nil) {
        guard Self.supports(schemaID: schemaID),
              let decoder = SentenceRimeDecoder(engine: engine, schemaID: schemaID, sourceSession: sourceSession) else { return nil }
        self.init(schemaID: schemaID, syllableChoices: decoder.syllableChoices, decode: decoder.decode)
    }

    init(schemaID: String, syllableChoices: ((String) -> [String])? = nil, decode: @escaping (String, Int) -> Reading?) {
        self.schemaID = schemaID
        self.decode = decode
        self.syllableChoices = syllableChoices ?? { decode($0, 9)?.choices ?? [] }
    }

    var focusedRange: NSRange? {
        guard let focus else { return nil }
        return NSRange(location: pieces.prefix(focus).reduce(0) { $0 + $1.text.utf16.count },
                       length: pieces[focus].text.utf16.count)
    }

    func append(_ text: String) -> Bool {
        guard !text.isEmpty else { return false }
        var previous = raw.utf8.last
        for byte in text.utf8 {
            guard (97...122).contains(byte) || (byte == 39 && previous != nil && previous != 39) else { return false }
            previous = byte
        }
        raw += text
        refresh()
        return true
    }

    func backspace() -> Bool {
        guard !raw.isEmpty else { return false }
        raw.removeLast()
        let length = raw.utf8.count
        frozen.removeAll { $0.keys.upperBound > length }
        refresh()
        return true
    }

    func reset() {
        raw = ""
        frozen.removeAll()
        refresh()
    }

    @discardableResult
    func moveFocus(_ delta: Int) -> Bool {
        guard !pieces.isEmpty, delta == 1 || delta == -1 else { return false }
        let index = focus.map { ($0 + delta + pieces.count) % pieces.count } ?? (delta > 0 ? 0 : pieces.count - 1)
        let piece = pieces[index]
        let reading = keyString(piece.keys)
        focus = index
        candidatePage = 0
        alternatives = [piece.text]
        var seen: Set<String> = [piece.text]
        for value in syllableChoices(reading) where alternatives.count < Int(BB_SENTENCE_CHOICE_LIMIT) {
            if value.count == 1, value.unicodeScalars.first?.properties.isIdeographic == true,
               seen.insert(value).inserted {
                alternatives.append(value)
            }
        }
        return true
    }

    @discardableResult
    func moveCandidatePage(_ delta: Int) -> Bool {
        guard delta == 1 || delta == -1 else { return false }
        let page = candidatePage + delta
        guard (0..<candidatePageCount).contains(page) else { return false }
        candidatePage = page
        return true
    }

    @discardableResult
    func selectCandidate(at index: Int) -> Bool {
        guard let focus, candidates.indices.contains(index) else { return false }
        // Revisiting an earlier confirmed syllable must retain explicit choices
        // already made to its right. The remaining live suffix is decoded anew.
        if focus >= frozen.count {
            frozen = Array(pieces.prefix(focus + 1))
        }
        frozen[focus].text = candidates[index]
        refresh()
        return true
    }

    private func keyString(_ range: Range<Int>) -> String {
        String(decoding: raw.utf8.dropFirst(range.lowerBound).prefix(range.count), as: UTF8.self)
    }

    private func refresh() {
        focus = nil
        candidatePage = 0
        alternatives.removeAll()
        pieces = frozen
        let start = frozen.last?.keys.upperBound ?? 0
        let input = raw.utf8
        let suffixStart = start + input.dropFirst(start).prefix(while: { $0 == 39 }).count
        let remaining = keyString(suffixStart..<input.count)
        preview = frozen.map(\.text).joined()
        guard !remaining.isEmpty else { return }

        // First try the complete phrase, including its left context. If Rime's
        // current reading disagrees with an explicit choice, protect it and
        // obtain the best separate decoding for the still-unconfirmed suffix.
        if !frozen.isEmpty, let whole = decode(raw, 1),
           let best = whole.choices.first,
           let aligned = align(spelling: whole.spelling, output: best, start: 0),
           aligned.count >= frozen.count,
           zip(frozen, aligned).allSatisfy({ $0.keys == $1.keys && $0.text == $1.text }) {
            pieces = aligned
            preview = best
            return
        }
        guard let reading = decode(remaining, 1), let best = reading.choices.first else {
            preview += remaining
            return
        }
        preview += best
        if let aligned = align(spelling: reading.spelling, output: best, start: suffixStart) {
            pieces += aligned
        }
    }

    /// Align one Han character per displayed syllable. A literal untranslated
    /// tail can stay visible while the prefix is edited. Ambiguous completions,
    /// expansions and custom preedit formats still get the complete preview.
    private func align(spelling: String, output: String, start: Int) -> [Piece]? {
        let tokens = spelling.split { $0.isWhitespace || $0 == "'" }
        guard !tokens.isEmpty else { return nil }
        var characters = output[...]

        let bytes = Array(raw.utf8)
        var position = start
        var result = [Piece]()
        for token in tokens {
            while position < bytes.count && bytes[position] == 39 { position += 1 }
            guard position < bytes.count, let character = characters.first else { return nil }
            guard character.unicodeScalars.first?.properties.isIdeographic == true else {
                return String(characters) == keyString(position..<bytes.count) ? result : nil
            }
            characters = characters.dropFirst()
            let length: Int
            if schemaID == "rime_ice" {
                let displayed = token.replacingOccurrences(of: "ü", with: "v")
                length = displayed.utf8.count
                guard position + length <= bytes.count else { return nil }
                let source = String(decoding: bytes[position..<position + length], as: UTF8.self)
                guard Self.displayedFullPinyin(source) == Self.displayedFullPinyin(displayed) else { return nil }
            } else {
                // Both bundled shuangpin schemes expand preedit to full pinyin.
                // A complete typed syllable is two keys. A one-letter reading is
                // unambiguous only at a typed separator or the input's end.
                let hasSecond = position + 1 < bytes.count && bytes[position + 1] != 39
                length = hasSecond ? 2 : 1
            }
            let range = position..<(position + length)
            result.append(Piece(keys: range, text: String(character)))
            position = range.upperBound
        }
        return characters.isEmpty && bytes.dropFirst(position).allSatisfy { $0 == 39 } ? result : nil
    }

    private static func displayedFullPinyin(_ spelling: String) -> String {
        switch spelling {
        case "nue": return "nve"
        case "lue": return "lve"
        default:
            if let first = spelling.first, "jqxy".contains(first), spelling.dropFirst().first == "v" {
                return String(first) + "u" + spelling.dropFirst(2)
            }
            return spelling
        }
    }
}

private final class SentenceRimeDecoder {
    let engine: RimeEngine
    let session: UInt64

    init?(engine: RimeEngine, schemaID: String, sourceSession: UInt64?) {
        if let sourceSession {
            guard engine.currentSchema(session: sourceSession) == schemaID else { return nil }
        }
        let session = engine.createSession()
        guard session != 0 else { return nil }
        self.engine = engine
        self.session = session
        guard engine.selectSchema(schemaID, session: session),
              engine.currentSchema(session: session) == schemaID else { return nil }
        if let sourceSession {
            // The settings catalog omits the script switch because the native
            // language menu owns it. All three supported schemas declare it.
            let switches = engine.inputOptions(schema: schemaID).map(\.name) + ["traditionalization"]
            for name in switches {
                engine.setOption(name, engine.getOption(name, session: sourceSession), session: session)
            }
        }
        engine.setOption("ascii_mode", false, session: session)
    }

    deinit { engine.destroySession(session) }

    func syllableChoices(_ input: String) -> [String] {
        let capacity = Int(BB_SENTENCE_CHOICE_LIMIT)
        let stride = Int(BB_SENTENCE_CHOICE_BYTES)
        var storage = [CChar](repeating: 0, count: capacity * stride)
        let count = input.withCString { BBRimeSyllableChoices(session, $0, &storage, Int32(capacity)) }
        guard count > 0 else { return [] }
        return storage.withUnsafeBufferPointer { buffer in
            (0..<Int(count)).map { String(cString: buffer.baseAddress!.advanced(by: $0 * stride)) }
        }
    }

    func decode(_ input: String, count: Int) -> SentenceTypingSession.Reading? {
        let stride = 4096
        var storage = [CChar](repeating: 0, count: stride * count)
        var spelling = [CChar](repeating: 0, count: stride)
        let found = input.withCString { rawInput in
            BBRimeDecodeSentence(session, rawInput, &storage, UInt64(stride), Int32(count), &spelling, UInt64(stride))
        }
        guard found > 0 else { return nil }
        let choices = storage.withUnsafeBufferPointer { buffer in
            (0..<Int(found)).map { String(cString: buffer.baseAddress!.advanced(by: $0 * stride)) }
        }
        return .init(spelling: String(cString: spelling), choices: choices)
    }
}
