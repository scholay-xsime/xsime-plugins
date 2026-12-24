// Copyright 2026 scholay
// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// The rules of LaTeX (builtin.latex) and Polisher (builtin.polisher), which
// share one implementation: modes, instructions, input limits, answer.
//
// The caller supplies: the text and the number of pasted images in the Buffer,
// whether its connector is ready and can send images, and the answer. Requests,
// focus, delivery and image decoding stay with the platform.
namespace rimes::latex {

enum class Error { Format, TooLarge, Rejected };
const char* Message(Error error);
struct Failure : std::runtime_error {
    Error code;
    explicit Failure(Error value) : std::runtime_error(Message(value)), code(value) {}
};

enum class Kind { Polisher, Latex };
enum class Mode { NaturalLanguage, Image }; // Polisher ignores it
const char* PluginID(Kind kind);
const char* Name(Kind kind);
const char* ModeID(Mode mode); // as stored on the Mac
const char* ModeTitle(Mode mode);
std::vector<Mode> Modes(bool images_supported);
Mode ModeFrom(std::string_view stored, bool images_supported);

// UTF-8 bytes unless the name says otherwise.
inline constexpr std::size_t kSourceLimit = 256 * 1024, kWireLimit = 1024 * 1024, kResultLimit = 12000, kTitleLimit = 200;
inline constexpr std::size_t kBlockCount = 20, kImageCount = 3, kImageLimit = 4 * 1024 * 1024, kPasteLimit = 8 * 1024 * 1024;
struct Size { int width = 0, height = 0; };
// Clipboard pixels (PNG, TIFF, JPEG) before decoding: the size to scale to and
// store as PNG, or nothing when the picture is refused. The PNG must then
// satisfy AcceptsImage.
std::optional<Size> PastedImageSize(std::size_t bytes, int width, int height);
bool AcceptsImage(std::size_t png_bytes);

// The instructions of the packages (version 1.1.0). A platform that installs
// packages passes the installed text to Prompt instead.
const char* Instruction(Kind kind, Mode mode);
std::string Prompt(std::string_view instruction, std::string_view source);
extern const char kSystemPrompt[]; // for chat completion connectors

struct Input {
    Kind kind = Kind::Latex;
    Mode mode = Mode::NaturalLanguage;
    std::string text;         // without the images
    std::size_t images = 0;
    bool images_supported = false;
    bool reviewed = true;     // false while the Buffer holds plug-in content nobody has checked
    bool ready = true;        // the connector
    std::string reason;       // why it is not
};
bool CanGenerate(const Input& input);
std::string Status(const Input& input); // while nothing runs and there is no result

// The connector's whole answer: {"blocks":[...]}, fenced or not, or plain text.
std::string DecodeAnswer(std::string_view raw);
// The same for a connector that has already split it into blocks.
std::string CleanAnswer(const std::vector<std::string>& blocks);

namespace text {
inline constexpr char kReady[] = "结果已就绪，可复制或投递", kWaiting[] = "等待生成", kProcessing[] = "正在生成", kUpdating[] = "正在整理",
    kInstructionMissing[] = "插件内容不可用，请在插件设置中检查安装状态", kConnectorMissing[] = "生成连接器不可用",
    kSourceRole[] = "入", kProviderHint[] = "选择 AI 连接器", kModeHint[] = "选择公式的输入方式；PNG 模式可粘贴图片",
    kImageCard[] = "公式图片";
const char* TargetRole(Kind kind);
const char* SourcePlaceholder(Kind kind, Mode mode);
std::string RequestDescription(Kind kind, std::string_view provider);
std::string Connecting(std::string_view provider);
} // namespace text
} // namespace rimes::latex
