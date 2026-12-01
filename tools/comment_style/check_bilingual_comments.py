#!/usr/bin/env python3
"""Check bilingual comments in source files owned by this repository.
检查本仓库自有源码中的注释是否满足双语规范。
"""

from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

OWNED_ROOTS = ("src", "include", "tests", "tools", "cmake", "samples")
OWNED_ROOT_FILES = ("build.ps1", "CMakeLists.txt")
C_LIKE_EXT = {".c", ".h", ".cpp", ".hpp", ".js", ".sh", ".cmake"}
HASH_EXT = {".py", ".ps1"}
EXCLUDED_PARTS = {
    "deps",
    "build",
    "assets",
    "vendor",
    "visual-out",
    "patch",
    "wptcache",
    "node_modules",
    "idl_layer_generated.h",
}
CJK_RE = re.compile(r"[\u3400-\u9fff]")
LATIN_WORD_RE = re.compile(r"[A-Za-z]{2,}")
LATIN_CHAR_RE = re.compile(r"[A-Za-z]")
DIRECTIVE_PREFIXES = (
    "clang-format",
    "clang-tidy",
    "NOLINT",
    "eslint",
    "prettier",
    "SPDX-",
    "Copyright",
    "Copyright (c)",
    "include ",
    "define ",
    "pragma ",
    "ifndef ",
    "endif",
    "elif ",
    "else",
    "if ",
    "undef ",
    "line ",
    "error ",
    "warning ",
    "-*-",
    "vim:",
    "noqa",
    "type: ignore",
)


@dataclass
class CommentBlock:
    path: str
    start_line: int
    end_line: int
    text: str
    doc: bool
    style: str

    @property
    def location(self) -> str:
        return f"{self.path}:{self.start_line}"


def git_root() -> Path:
    """Return the repository root from Git.
    从 Git 获取仓库根目录。
    """
    out = subprocess.check_output(["git", "rev-parse", "--show-toplevel"], text=True)
    return Path(out.strip())


def is_owned(path: str) -> bool:
    """Return whether a repository-relative path is in style scope.
    判断仓库相对路径是否在规范范围内。
    """
    parts = Path(path).parts
    if any(p in EXCLUDED_PARTS for p in parts):
        return False
    if path in OWNED_ROOT_FILES:
        return True
    if not parts or parts[0] not in OWNED_ROOTS:
        return False
    suffix = Path(path).suffix.lower()
    return suffix in C_LIKE_EXT or suffix in HASH_EXT


def owned_files(root: Path, changed_only: bool) -> list[str]:
    """List owned source files, optionally only changed ones.
    列出自有源码文件；可只返回变更文件。
    """
    if changed_only:
        names: set[str] = set()
        for args in (
            ["git", "diff", "--cached", "--name-only", "--diff-filter=ACMR"],
            ["git", "diff", "--name-only", "--diff-filter=ACMR"],
        ):
            try:
                out = subprocess.check_output(args, cwd=root, text=True)
            except subprocess.CalledProcessError:
                continue
            names.update(x for x in out.splitlines() if x.strip())
        try:
            out = subprocess.check_output(
                ["git", "ls-files", "--others", "--exclude-standard"], cwd=root, text=True
            )
            names.update(x for x in out.splitlines() if x.strip())
        except subprocess.CalledProcessError:
            pass
        return sorted(p for p in names if is_owned(p))

    out = subprocess.check_output(["git", "ls-files"], cwd=root, text=True)
    files = [x for x in out.splitlines() if is_owned(x)]
    return sorted(files)


def _append_comment(
    blocks: list[CommentBlock],
    path: str,
    start: int,
    end: int,
    text: str,
    style: str,
    doc: bool = False,
) -> None:
    """Append a comment block unless it is empty.
    追加非空注释块。
    """
    cleaned = text.strip()
    if cleaned:
        blocks.append(CommentBlock(path, start, end, cleaned, doc, style))


def scan_c_like(path: str, text: str) -> list[CommentBlock]:
    """Extract C-like line and block comments, ignoring strings.
    提取 C 风格的行注释和块注释，跳过字符串字面量。
    """
    blocks: list[CommentBlock] = []
    i = 0
    n = len(text)
    line = 1
    while i < n:
        ch = text[i]
        nxt = text[i + 1] if i + 1 < n else ""
        if ch == "\n":
            line += 1
            i += 1
            continue
        if ch in ("'", '"', "`"):
            quote = ch
            i += 1
            while i < n:
                c = text[i]
                if c == "\\":
                    i += 2
                    continue
                if c == quote:
                    i += 1
                    break
                if c == "\n":
                    line += 1
                i += 1
            continue
        if ch == "/" and nxt == "/":
            start = line
            j = text.find("\n", i)
            if j < 0:
                j = n
            raw = text[i + 2 : j if j >= 0 else n]
            _append_comment(blocks, path, start, start, raw, "line")
            i = j if j >= 0 else n
            continue
        if ch == "/" and nxt == "*":
            start = line
            marker = text[i + 2 : i + 4]
            inline = marker in ("*<", "!<")
            doc = not inline and bool(marker) and marker[0] in ("*", "!")
            close = text.find("*/", i + 2)
            if close < 0:
                close = n
            raw = text[i + 2 : close]
            line += raw.count("\n")
            end = start + raw.count("\n")
            _append_comment(blocks, path, start, end, raw, "block", doc)
            i = close + 2 if close + 2 <= n else n
            continue
        i += 1
    return blocks


def scan_hash_like(path: str, text: str) -> list[CommentBlock]:
    """Extract line comments for Python, PowerShell, and CMake.
    提取 Python、PowerShell 和 CMake 的行注释。
    """
    blocks: list[CommentBlock] = []
    for idx, line_text in enumerate(text.splitlines(), start=1):
        stripped = line_text.lstrip()
        if stripped.startswith("<#") or stripped.startswith("#>"):
            continue
        if stripped.startswith("#") and not stripped.startswith("#!"):
            _append_comment(blocks, path, idx, idx, stripped[1:], "hash")
    return blocks


def scan_file(path: str, text: str) -> list[CommentBlock]:
    """Dispatch the scanner by file type.
    按文件类型选择扫描器。
    """
    suffix = Path(path).suffix.lower()
    if suffix in HASH_EXT or path == "CMakeLists.txt" or suffix == ".cmake":
        return scan_hash_like(path, text)
    return scan_c_like(path, text)


def is_directive(block: CommentBlock) -> bool:
    """Return whether a block is a tool directive rather than prose.
    判断注释块是否只是工具指令而非说明文字。
    """
    text = block.text.strip()
    if not text:
        return True
    if CJK_RE.search(text):
        return False
    for prefix in DIRECTIVE_PREFIXES:
        if text.startswith(prefix):
            return True
    if re.fullmatch(r"[\w./:+-]+", text):
        return True
    # Fragments of embedded JS string literals (URLs, concatenations) are code,
    # not prose comments; the scanner can surface them when a raw string nests quotes.
    # 内嵌 JS 字符串字面量的片段（URL、拼接）属于代码，不是说明注释；
    # 扫描器在原始字符串里嵌套引号时可能把它们误报出来。
    if text.rstrip().endswith(",") and "://" in text:
        return True
    if text.startswith("www.") and text.rstrip().endswith(","):
        return True
    if text.startswith('" +') or text.startswith("+ "):
        return True
    # Closing namespace markers (`// namespace foo`) carry no prose to translate.
    # 命名空间结束标记（`// namespace foo`）只是定位符号，没有需要翻译的说明文字。
    if re.fullmatch(r"namespace\s+\w+", text):
        return True
    return False


def has_english_prose(text: str) -> bool:
    """Require at least one line that is written in English, not just identifiers.
    要求至少有一行是英文行文，而不只是标识符。
    """
    for line in text.splitlines():
        stripped = line.strip()
        if not stripped or CJK_RE.search(stripped):
            continue
        words = LATIN_WORD_RE.findall(stripped)
        latin_chars = len(LATIN_CHAR_RE.findall(stripped))
        visible_chars = len(re.sub(r"\s+", "", stripped))
        if len(words) >= 4 and latin_chars * 2 >= visible_chars:
            return True
    return False


def is_divider_block(block: CommentBlock) -> bool:
    """Section dividers are structural markers, not prose comments.
    分节横线是结构标记，不属于散文注释。
    """
    lines = [line.strip() for line in block.text.splitlines() if line.strip()]
    return bool(lines) and all(re.match(r"^[-=*#/]{3,}", line) for line in lines)


def check_block(block: CommentBlock) -> str | None:
    """Return a violation reason, or None when the block is compliant.
    返回违规原因；合规时返回 None。
    """
    if is_directive(block):
        return None
    if is_divider_block(block):
        return None

    has_cjk = bool(CJK_RE.search(block.text))
    has_english = has_english_prose(block.text)

    if block.doc:
        if not has_cjk:
            return "Doxygen block is missing Chinese text / Doxygen 块缺少中文"
        if not has_english:
            return "Doxygen block is missing English prose / Doxygen 块缺少英文行文"
        if "@brief" not in block.text:
            return "Doxygen block is missing @brief / Doxygen 块缺少 @brief"
        return None

    if block.style == "line":
        # Consecutive // lines are grouped later by the caller.
        # 连续的 // 行由调用方合并成块。
        pass
    if block.text.lstrip().startswith("*<"):
        # Inline field docs are Doxygen member notes, not prose blocks.
        # 字段行内注释是 Doxygen 成员说明，不属于散文注释块。
        return None
    if not has_cjk:
        return "comment is missing Chinese text / 注释缺少中文"
    if not has_english:
        return "comment is missing English prose / 注释缺少英文行文"
    return None


def merge_adjacent_line_blocks(blocks: list[CommentBlock]) -> list[CommentBlock]:
    """Merge consecutive // or # comments separated only by line breaks.
    合并仅被换行分隔的连续 // 或 # 注释。
    """
    merged: list[CommentBlock] = []
    for block in blocks:
        if (
            merged
            and block.style in ("line", "hash")
            and merged[-1].style == block.style
            and block.start_line == merged[-1].end_line + 1
        ):
            prev = merged[-1]
            prev.text = prev.text + "\n" + block.text
            prev.end_line = block.end_line
            prev.doc = prev.doc or block.doc
        else:
            merged.append(block)
    return merged


def changed_line_ranges(root: Path) -> dict[str, list[tuple[int, int]] | None]:
    """Map changed files to new-line ranges; None means every line.
    把变更文件映射到新行区间；None 表示整个文件。
    """
    ranges: dict[str, list[tuple[int, int]] | None] = {}
    for args in (
        ["git", "diff", "--cached", "--unified=0", "--no-color"],
        ["git", "diff", "--unified=0", "--no-color"],
    ):
        try:
            out = subprocess.check_output(args, cwd=root, text=True)
        except subprocess.CalledProcessError:
            continue
        current: str | None = None
        for line in out.splitlines():
            if line.startswith("+++ b/"):
                current = line[6:]
                if is_owned(current):
                    ranges.setdefault(current, [])
                continue
            if not line.startswith("@@ ") or current is None or not is_owned(current):
                continue
            match = re.search(r"\+(\d+)(?:,(\d+))?", line)
            if not match:
                continue
            start = int(match.group(1))
            count = int(match.group(2) or "1")
            if count > 0:
                ranges[current].append((start, start + count - 1))

    try:
        out = subprocess.check_output(
            ["git", "ls-files", "--others", "--exclude-standard"], cwd=root, text=True
        )
        for rel in out.splitlines():
            if is_owned(rel):
                ranges[rel] = None
    except subprocess.CalledProcessError:
        pass
    return ranges


def main() -> int:
    """Run the command-line checker.
    运行命令行检查器。
    """
    parser = argparse.ArgumentParser(description="Check bilingual source comments / 检查源码注释双语规范")
    parser.add_argument("--changed", action="store_true", help="Only changed files / 只检查变更文件")
    parser.add_argument("--strict", action="store_true", help="Exit 1 on violations / 有违规时退出 1")
    parser.add_argument("--max", type=int, default=200, help="Maximum violations to print / 最多打印条数")
    args = parser.parse_args()

    root = git_root()
    files = owned_files(root, args.changed)
    ranges = changed_line_ranges(root) if args.changed else {}
    violations: list[tuple[CommentBlock, str]] = []
    checked = 0
    skipped = 0

    for rel in files:
        path = root / rel
        try:
            text = path.read_text(encoding="utf-8")
        except UnicodeDecodeError:
            skipped += 1
            continue
        for block in merge_adjacent_line_blocks(scan_file(rel, text)):
            if args.changed:
                # Skip untouched legacy blocks so migration can proceed in slices.
                # 跳过未改动的存量注释块，让迁移可以按切片推进。
                if rel not in ranges:
                    continue
                file_ranges = ranges[rel]
                if file_ranges is not None and not any(
                    start <= block.end_line and block.start_line <= end
                    for start, end in file_ranges
                ):
                    continue
            checked += 1
            reason = check_block(block)
            if reason:
                violations.append((block, reason))

    for block, reason in violations[: args.max]:
        print(f"{block.location}: {reason}")
        first = block.text.splitlines()[0].strip()
        print(f"    {first[:120]}")

    print(
        f"files={len(files)} blocks={checked} violations={len(violations)} skipped={skipped}"
        f" mode={'changed' if args.changed else 'all'}"
    )
    if args.strict and violations:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
