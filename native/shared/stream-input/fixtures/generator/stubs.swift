// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
// Stands in for the parts of the app StreamInputPlugin.swift touches: virtual
// time, a scripted Rime, no windows. The chord surface is never reached.
import Foundation
// Virtual time: shadows Foundation.Timer / RunLoop inside this module.
enum Clock { static var now: Int = 0; static var timers: [Timer] = []
  static func advance(to t: Int) {
    while let next = timers.filter({ $0.valid && $0.due <= t }).min(by: { $0.due < $1.due }) { now = max(now, next.due); next.fire() }
    now = t; timers.removeAll { !$0.valid }
  }
}
final class Timer { let due: Int; var valid = true; let block: (Timer) -> Void; let repeats: Bool
  init(timeInterval: TimeInterval, repeats: Bool, block: @escaping (Timer) -> Void) { due = Clock.now + Int((timeInterval * 1000).rounded()); self.block = block; self.repeats = repeats }
  func fire() { guard valid else { return }; valid = false; block(self) }
  func invalidate() { valid = false }
}
final class RunLoop { static let main = RunLoop(); enum Mode { case common }
  func add(_ t: Timer, forMode: Mode) { if !t.repeats { Clock.timers.append(t) } } }
struct FocusToken: Hashable { let n: Int }
struct PluginKey: Hashable { enum Domain { case builtIn }; let domain: Domain; let rawID: String }
enum BuiltInPluginID { static let streamInput = "builtin.stream-input" }
enum AITextProviderKind: String { case openAICompatible = "openai-compatible"; var displayName: String { "测试引擎" } }
enum PluginConfigurationCatalog { static func streamInputSettings() -> StreamInputPluginSettings { .init(connectorKind: .openAICompatible, candidateCount: 5, responsePace: .balanced) } }
enum PluginConfigurationNotificationKey { static let pluginID = "id" }
final class BufferModel { static let shared = BufferModel(); var enabled = true; func capturesInput(for: FocusToken) -> Bool { true }
  enum Origin { case processor(id: String, allowsRemoteMirror: Bool) }
  struct Block { let id: UUID; let text: String; let origin: Origin } }
final class BufferPluginSelectionStore { static let shared = BufferPluginSelectionStore(); func isSelected(_: PluginKey) -> Bool { true } }
final class Ctl { func resolveCompositionForWorkbenchTransition(target: Target) {} }
final class Target { var isExternalTarget = true; var controller: Ctl? }
final class InputFocusCoordinator { static let shared = InputFocusCoordinator()
  func liveTarget(expected: FocusToken? = nil, forceOverlayVisibilityRefresh: Bool) -> Target? { nil } }
func IsSecureEventInputEnabled() -> Bool { false }
extension Notification.Name {
  static let activeBufferPluginDidChange = Self("a"), bufferModelDidChange = Self("b"), openAICompatibleConfigurationDidChange = Self("c"), pluginConfigurationDidChange = Self("d"), inputConfigurationDidChange = Self("e"), chordExtensionDidChange = Self("f"), chordKeymapWillChange = Self("g"), chordKeymapDidChange = Self("h"), derivedBufferWorkspaceDidChange = Self("i")
}
struct OpenAICompatibleConfiguration { var baseURL = "https://example.com/v1", model = "m", apiKey = ""; func validated() throws -> Self { self } }
enum OpenAICompatibleEndpoint { static func chatCompletionsURL(from: String) throws -> URL { URL(string: from)! } }
final class OpenAICompatibleConfigurationStore { static let shared = OpenAICompatibleConfigurationStore() }
final class StreamInputConfiguredAITextProvider { static let shared: any AITextProvider = OpenAICompatibleTextProvider(configurationStore: .shared) }
final class OpenAICompatibleTextProvider: AITextProvider { let kind = AITextProviderKind.openAICompatible; let availability = AITextProviderAvailability.ready
  init(configurationStore: OpenAICompatibleConfigurationStore) {}
  func generate(_ request: AITextProviderRequest, onEvent: @escaping (AITextProviderEvent) -> Void, completion: @escaping (Result<[AITextProviderBlock], AITextProviderError>) -> Void) -> any AITextCancellable { fatalError() } }
enum RimeShortcutPreferences { enum Kind { case deliverBuffer }; struct Shortcut { let displayTitle = "⏎" }; static func shortcut(for: Kind) -> Shortcut { Shortcut() } }
enum IMELog { static func write(_: String) {} }
struct BufferDeliveryTerminalSourceReceipt: Equatable { let workspaceID: String; let generation: UInt64; let generationAfterConsumption: UInt64; let consumedBlockIDs: Set<UUID> }
protocol DerivedBufferWorkspace: AnyObject {}
final class RimeEngine { var live = false; func sessionExists(_: UInt64) -> Bool { live }; func clearComposition(session: UInt64) {}; func hasSharedDataFile(_: String) -> Bool { true }; func start() -> Bool { true }; var hasOctagram: Bool { true }
  func createSession() -> UInt64 { live = true; return 1 }; func selectSchema(_: String, session: UInt64) -> Bool { true }; func destroySession(_: UInt64) { live = false }; func setOption(_: String, _: Bool, session: UInt64) {}
  func decodeCandidateTexts(input: String, maximumCount: Int, session: UInt64) -> [String]? { let n = input.utf8.count
    switch n % 5 { case 0: return nil; case 1: return ["你好ab", ""]; default: return Array(["读\(n)", " 读\(n) ", "另读\(n)", "x", "三读\(n)"].prefix(maximumCount)) } } }
// Runs work at once, so that a local decode ends inside the step that starts it.
final class DispatchQueue { enum Q { case userInteractive }; static let main = DispatchQueue(label: "", qos: .userInteractive); init(label: String, qos: Q) {}; func async(_ f: @escaping () -> Void) { f() } }
// Chord surface: never reached by the driver.
enum FlyChordHalf { case left, right }
enum FlyChordSettlementPolicy: Equatable { case sameBatchOnly, independentHalves }
struct FlyChordKeyEvent: Equatable { let keycode: Int32; let mask: Int32 }
enum FlyChordPressDecision { case consume; case process([FlyChordKeyEvent]) }
enum FlyChordBatchShape: Equatable { case leftOnly, rightOnly, bothHalves; init?(keys: [(keycode: Int32, mask: Int32)], layout: ChordKeymapProfile? = nil) { return nil } }
struct FlyChordBatchState { var hasPending: Bool { false }; mutating func stage(_: FlyChordKeyEvent, policy: FlyChordSettlementPolicy, layout: ChordKeymapProfile?) -> FlyChordPressDecision { .consume }
  mutating func noteHandled(_: FlyChordKeyEvent) {}; mutating func settle() -> [FlyChordKeyEvent] { [] }; mutating func reset() {} }
struct ChordKeymapEntry: Equatable { enum Kind { case syllable, fragment }; let keys: String; let output: String; let kind: Kind }
struct ChordKeymapProfile: Equatable { let schemaID: String; let alphabet: String; let mappings: [ChordKeymapEntry]; var isNative: Bool { false }; func half(for: Int32) -> FlyChordHalf? { nil } }
final class ChordKeymapStore { static let shared = ChordKeymapStore(); let activeProfile = ChordKeymapProfile(schemaID: "x", alphabet: "", mappings: []) }
final class ChordKeymapActivationCoordinator { static let shared = ChordKeymapActivationCoordinator(); let isApplying = false }
struct ChordExtensionConfiguration { let isEnabled = false; let settlementPolicy = FlyChordSettlementPolicy.independentHalves }
final class ChordExtensionStore { static let shared = ChordExtensionStore(); let configuration = ChordExtensionConfiguration() }
struct InputConfiguration { enum K { case chord, mutual, sequential }; let keyingMode: K }
enum InputConfigurationResolver { static func profile(for: InputConfiguration) -> ChordKeymapProfile? { nil } }
enum FlyChordLearningIdentity { static let schemaID = "x" }
enum FlyChordLayout { static func half(for: Int32) -> FlyChordHalf? { nil } }
struct FlyChordSchema { struct M { let chord: String; let output: String; let sourceOrder: Int }; let schemaID: String; let alphabet: String; let mappings: [M] }
enum ChordSettings { static let duration: TimeInterval = 0.05 }
