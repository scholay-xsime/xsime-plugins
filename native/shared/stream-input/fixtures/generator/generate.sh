#!/bin/bash
# Copyright 2026 scholay
# SPDX-License-Identifier: Apache-2.0
# On a Mac: compiles the unchanged Mac rules with stand-ins for the app around
# them and writes the fixture. Usage: generate.sh <app checkout> [scale seed traces output]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
app=$1
native=$here/../../../../macos
host=$app/Sources/RimeBuffer
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

declaration() { awk -v start="$1" 'index($0, start) == 1 { on = 1 } on { print } on && /^}/ { exit }' "$2"; }

# Off the main queue's rules and with one function visible to the driver; no rule changes.
sed -e '/^import Carbon.HIToolbox$/d' -e '/dispatchPrecondition(condition: .onQueue(.main))/d' \
    -e 's/private func openAIConfigurationDidChange/func openAIConfigurationDidChange/' \
    "$native/StreamInputPlugin.swift" > "$work/StreamInputPlugin.swift"
cp "$native/StreamInputInferenceEngine.swift" "$native/StreamInputPinyinHints.swift" \
   "$host/SemanticBlockSegmenter.swift" "$host/RimeKey.swift" "$here/main.swift" "$here/stubs.swift" "$work/"
{
    echo "import Foundation"
    for name in "enum AITextRuntimeLimits" "enum AITextProviderAvailability" "enum AITextProviderError" \
        "enum AITextProviderOutputContract" "struct AITextImageInput" "struct AITextProviderRequest" \
        "struct AITextProviderBlock" "enum AITextProviderActivityKind" "struct AITextProviderActivity:" \
        "enum AITextProviderEvent" "protocol AITextCancellable" "protocol AITextProvider:" "enum AITextResultDecoder" \
        "enum AITextProviderStreamingOutput" "enum AITextPartialJSONBlocks" "enum AITextOpenAIRequestBuilder"; do
        declaration "$name" "$host/AITextPlugins.swift"
    done | sed -e 's/AIProviderRouteReference/String/' -e 's/AITextSkillKind/String/'
    for name in "struct TranslationOutputBlock" "struct TranslationRailSnapshot" "struct TranslationOutputRow"; do
        declaration "$name" "$native/AppleTranslationPlugin.swift"
    done
    declaration "struct AITextWorkspaceOutputBlock" "$native/OfficialAIWorkspace.swift"
    for name in "enum StreamInputResponsePace" "struct StreamInputPluginSettings"; do
        declaration "$name" "$host/PluginConfigurationCatalog.swift"
    done
} > "$work/extract.swift"
xcrun swiftc -Onone -suppress-warnings -o "$work/driver" "$work"/*.swift
"$work/driver" "${2:-1}" "${3:-18}" "${4:-16}" "${5:-$here/../mac.json}"
