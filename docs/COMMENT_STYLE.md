# Code Comment and Commit Message Style / 代码注释与提交信息规范

## 1. Decision / 结论

Use **Chromium comment culture as the baseline**, and **Doxygen syntax only for public API documentation**.

以 **Chromium 注释风格为基线**，**只在公共 API 文档上使用 Doxygen 语法**。

They are not competitors:

- Chromium defines *where* comments go and *what* they should explain: why the code exists, invariants, trade-offs, and hazards. It uses `//` and avoids documentation-tag noise in implementation code.
- Doxygen defines *machine-readable API documentation syntax*: `@brief`, `@details`, `@param`, `@return`, `@throws`, and similar tags.

两者不是二选一：

- Chromium 规定注释放在哪里、解释什么：为什么需要这段代码、不变量、取舍和风险；实现代码统一用 `//`，避免文档标签噪音。
- Doxygen 规定可供工具生成的 API 文档语法：`@brief`、`@details`、`@param`、`@return`、`@throws` 等。

Do **not** put Doxygen tags on local variables, loop bodies, or internal helpers. Do **not** use Doxygen as an excuse to restate the function signature in prose.

不要给局部变量、循环体或内部辅助函数加 Doxygen 标签；也不要用 Doxygen 把函数签名换一种说法重复一遍。

## 2. Scope / 适用范围

Applies to source we own:

- `src/`, `include/`, `tests/`, `tools/`, `cmake/`, `samples/`, `build.ps1`, and root `CMakeLists.txt`.
- File types: `.c`, `.h`, `.cpp`, `.hpp`, `.js`, `.ps1`, `.py`, `.sh`, `.cmake`, `CMakeLists.txt`.

Excluded:

- `deps/` and other submodules or vendored upstream code.
- Generated files such as `src/idl_layer_generated.h`.
- `assets/`, build outputs, WPT caches, and third-party snapshots.

适用于我们自己维护的源码；`deps/`、上游 vendored 代码、生成文件、资源和构建产物不在范围内。

## 3. Bilingual format / 双语格式

### 3.1 Implementation comments / 实现注释

Use the language's line-comment marker: `//` for C, C++, and JavaScript; `#` for Python, PowerShell, and CMake. English first, Chinese second. Keep the `EN:` and `ZH:` labels so the linter and reviewers can verify completeness.

使用该语言的单行注释符：C/C++/JavaScript 用 `//`，Python/PowerShell/CMake 用 `#`。英文在前、中文在后，并保留 `EN:` / `ZH:` 标签，便于检查和审阅。

```cpp
// EN: Keep the old event alive because the nested error report must not
//     overwrite window.event.
// ZH: 保留旧事件，嵌套错误上报不能覆盖 window.event。
if (engine->reporting_error) {
    ...
}
```

Rules:

- A comment block must contain both `EN:` and `ZH:` with non-empty content.
- Long English lines wrap with `//     `; long Chinese lines wrap with `//     `.
- Do not use trailing `//` comments on code lines. Move the comment above the statement.
- TODO format:
  ```cpp
  // TODO(alice): EN: Remove this fallback after the cross-realm bridge lands.
  //               ZH: 跨 realm 桥接落地后删除这个回退。
  ```
- File headers use the same `// EN:` / `// ZH:` pair.

规则：

- 每个注释块必须同时包含非空的 `EN:` 和 `ZH:`。
- 英文和中文续行都使用 `//     ` 对齐。
- 不在代码行尾写 `//` 注释；统一移到语句上方。
- TODO 使用 `TODO(name):`，英文和中文各一行。

### 3.2 Public API documentation / 公共 API 文档

Public headers use Doxygen blocks. Put the English text on the tag line and the Chinese text on an indented continuation line. This keeps one tag per fact and remains valid Doxygen input.

公共头文件使用 Doxygen 块。英文写在标签行，中文写在缩进续行；一个标签只描述一个事实，同时保持 Doxygen 可解析。

```cpp
/**
 * @file webglance.h
 * @brief Public host embedding API.
 *        webglance 宿主嵌入 API。
 *
 * @details
 * EN: All functions must run on the UI thread that created the parent window.
 * ZH: 所有函数都必须在创建父窗口的 UI 线程调用。
 */

/**
 * @brief Load HTML from memory.
 *        从内存加载 HTML。
 *
 * @param handle   Valid engine handle.
 *                 有效的引擎句柄。
 * @param html     UTF-8 HTML source.
 *                 UTF-8 HTML 源码。
 * @param base_dir Resource root; NULL uses the document URL.
 *                 资源根目录；NULL 时使用文档 URL。
 * @return 0 on success, -1 on failure.
 *         成功返回 0，失败返回 -1。
 * @throws None.
 *         不抛异常。
 */
```

Tag order:

1. `@file`
2. `@brief`
3. `@details`
4. `@param[in]`, `@param[out]`, `@param[in,out]`
5. `@return`
6. `@throws`
7. `@note`
8. `@warning`
9. `@see`
10. `@deprecated`

Do not add empty tags such as `@throws None` unless the contract is genuinely important. Prefer a short `@note` over a long prose block.

标签顺序固定；没有实际契约时不要写空的 `@throws` 之类标签，短 `@note` 优于大段散文。

### 3.3 Line width and tone / 行宽与语气

- Soft limit: 100 columns for comments; do not reflow code to satisfy comments.
- Write complete sentences. Explain **why**, not **what**.
- Prefer present tense and imperative mood for contracts; past tense is acceptable when describing historical decisions.
- Never leave commented-out code. Delete it; Git keeps the history.
- Keep names, API identifiers, and code snippets in English.

- 注释软上限 100 列；不要为了注释重排代码。
- 写完整句子；解释**为什么**，不要复述**做了什么**。
- 契约用现在时/祈使语气；描述历史决策可用过去时。
- 不留注释掉的代码，直接删除，历史交给 Git。
- 名称、API 标识符和代码片段保持英文。

## 4. Commit messages / 提交信息

Format:

```text
<type>(<scope>): <English summary> / <中文摘要>

EN:
<English body>

ZH:
<中文正文>

Refs: <issue/commit/URL>
```

Rules:

- `type`: `feat`, `fix`, `refactor`, `docs`, `test`, `build`, `chore`.
- Subject should be imperative English plus a concise Chinese summary; target 100 characters total, hard limit 120.
- Leave one blank line between subject and body.
- Keep `EN:` and `ZH:` sections semantically equivalent, not literal translations.
- Reference issue IDs or upstream links in `Refs:` when available.
- **Do not rewrite existing history by default.** Historical commit messages stay as-is; rewriting changes every hash and breaks clones, tags, and links. A separate `git filter-repo` migration needs explicit approval.

规则：

- `type` 使用 `feat`、`fix`、`refactor`、`docs`、`test`、`build`、`chore`。
- 标题为祈使句英文加简短中文摘要；总长目标 100 字符，硬上限 120。
- 标题与正文之间空一行。
- `EN:` 与 `ZH:` 语义等价，不做逐字直译。
- 有 issue 或上游链接时写入 `Refs:`。
- **默认不重写历史提交。** 改写会改变所有哈希，破坏克隆、标签和链接；如确需迁移，单独走 `git filter-repo` 并获得明确确认。

## 5. Migration / 迁移

- New code and modified comment blocks must follow this document immediately.
- Existing comments are migrated module by module; do not mix a whole-repository comment rewrite with behavioral changes.
- `tools/comment_style/check_bilingual_comments.py --changed` checks blocks that intersect changed lines. `--strict` is for CI after the baseline is clean.
- Generated and vendored files are never edited by hand.

- 新代码和本次修改到的注释块立即执行本规范。
- 存量注释按模块迁移；不要把全仓注释重写与行为改动混在一个提交里。
- 提交前使用 `tools/comment_style/check_bilingual_comments.py --changed`；基线清空后再在 CI 使用 `--strict`。
- 生成文件和 vendored 文件不手工修改。

## 6. Baseline and order / 基线与顺序

Baseline on 2026-12-01 after the first js_dom slices: **3,034 comment blocks, 2,617 violations** (initial baseline: 2,816). `include/` is clean; `js_dom.h` is clean; `js_dom.cpp` is partially migrated.

2026-12-01 基线（js_dom 首批切片后）：**3,034 个注释块，2,617 个违规**（初始基线为 2,816）。`include/` 已清零；`js_dom.h` 已清零；`js_dom.cpp` 部分迁移。

| Area | Blocks | Violations | Order |
| --- | ---: | ---: | --- |
| `include/` | 34 | 0 | done |
| `src/` | 2,846 | 2,469 | 1 |
| `tools/` | 61 | 58 | 2 |
| `CMakeLists.txt` | 37 | 37 | 3 |
| `samples/` | 24 | 24 | 4 |
| `tests/` | 20 | 18 | 5 |
| `cmake/` | 10 | 9 | 6 |
| `build.ps1` | 2 | 2 | 7 |

Do not migrate the whole `src/` tree in one commit. Split by subsystem (`js_dom`, `page_litehtml`, `host_api`, `net`, `canvas`, `webgl`, and so on), and keep each commit comment-only where possible.

不要用一个提交迁移整个 `src/`。按子系统拆分（`js_dom`、`page_litehtml`、`host_api`、`net`、`canvas`、`webgl` 等），每个提交尽量只改注释。
