# LaTeX and Polisher: portable core

The rules of `builtin.latex` and `builtin.polisher`, ported from `native/macos/ScholayAcademicPlugins.swift`, the two `plugin.json` files and the host's answer decoder. Polisher has no rules of its own beyond its instruction and labels.

The platform supplies the Buffer's text and number of pictures, whether plug-in content in it was reviewed, whether the connector is ready and can send pictures, and the answer. It also decodes pictures, sends requests, drops a result when the source changes and delivers it. `ModeFrom` falls back to text when pictures are not supported.

- Send `Prompt(Instruction(kind, mode), text)`. Chat connectors use `kSystemPrompt` as the system message.
- Pass the whole answer to `DecodeAnswer`, or ready blocks to `CleanAnswer`.
- A formula that begins with `{` or `[` outside the JSON form is refused, and a model that forgets to double its backslashes in JSON loses them (`\frac` becomes a form feed and `rac`). Both as on the Mac.

## Differences from the Mac

- With pictures in the image mode, the status is "可以生成", or "一次最多 3 张图片" for more. The Mac asks for a review or for text there although generation is possible.
- "当前连接器不支持图片" is new, for a platform that cannot send pictures.
- Text with a NUL is refused.

## Tests

`latex_core_tests fixtures/mac.json`. The fixture was recorded by compiling the unchanged Swift workspace, with the host's decoder copied from its source, against stand-ins for the Buffer and the connector.
