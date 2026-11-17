# deps/patches —— 第三方源码的本地补丁

`deps/` 下的库是 **submodule 指针**（gitlink），里面的文件内容不由本项目仓库追踪。
只要改过一行，`git status` 里就什么都看不见，别人 clone 下来构建出的东西和你手里的不是同一个。
这个目录就是用来消掉这个盲区的：**钉定提交 + 补丁 = 可复现的第三方树**。

| 补丁 | 目标 | 钉定提交 |
|---|---|---|
| `litehtml-local.patch` | `deps/litehtml` | `5ab33701846c003b13fbd1ea996ccc68be2b1001` |

`deps/litehtml` 当前偏离 21 个文件（63661 字节补丁），内容包括：

- 阶段 61/62/66/67/68 的 flex / table / text-shadow / object-fit 等布局修复；
- 阶段 24 的 `pointer-events: auto | none | all`（`string_id.h`、`css_values.h`、
  `css_properties.h/.cpp`、`style.cpp`、`render_item.cpp`）；
- 与它们配套的 `document_container.h`、`render_item.h`、`background.h` 等接口增补。

## 用法

首次取源码后（`git submodule update --init deps/litehtml` 会得到钉定提交 + LF 行尾）：

```powershell
cd deps\litehtml
& "C:\Program Files\Git\cmd\git.exe" apply -p1 ..\patches\litehtml-local.patch
```

先确认补丁能干净应用（`--check`），再真应用：

```powershell
& "C:\Program Files\Git\cmd\git.exe" apply -p1 --check ..\patches\litehtml-local.patch
```

补丁按 LF 行尾生成。如果你手上的 `deps/litehtml` 是 CRLF 检出，先统一成 LF 再应用
（`git apply` 的上下文匹配对行尾敏感，CRLF 文件会报 `patch does not apply`）。

## 重新生成

改过 `deps/litehtml` 之后，从钉定提交重新导出整份偏离（不要手写 diff）：

```powershell
cd C:\Users\LyuRongjian\Projects\mini-ele
# 1. 取一份干净的上游树（浅取一个提交即可）
git -C build\_lh_orig init --quiet
git -C build\_lh_orig remote add origin https://github.com/litehtml/litehtml.git
git -C build\_lh_orig fetch --quiet --depth 1 origin 5ab33701846c003b13fbd1ea996ccc68be2b1001
git -C build\_lh_orig checkout --quiet FETCH_HEAD
# 2. 归一化行尾后逐文件比对、生成补丁（脚本见下）
python build\_s24_lh_patch.py     # 生成 deps\patches\litehtml-local.patch
python build\_s24_lh_verify.py    # 在 %TEMP% 里应用并逐文件核对（应打印 mismatch 0）
```

两个脚本都不是构建依赖，只用于补丁维护，放在 `build\` 下（该目录不入库）。

## 规矩

- **补丁必须能解释**：每一段都要能对上某个阶段的验收，不接受"顺手改了"。
- **升级子模块前先重导补丁**：先 `git apply` 到新提交上试，冲突就人工移植，
  然后把 `deps/VERSIONS.md` 的钉定提交与这张表一起改。
- 只 include 不改的老规矩（`RULES.md` R1）对 `deps/litehtml` 已经不成立——
  这里确实改过源码，所以才有这张表和这份补丁。
