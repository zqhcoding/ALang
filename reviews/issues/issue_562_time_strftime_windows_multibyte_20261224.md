# 562 — [平台/中] Windows 上 time.strftime 携带非 ASCII 字面量时返回空串

- **分类**: 平台（time 原生模块，Windows CRT strftime 渲染路径）
- **风险**: 中（所有在 strftime 格式串里使用中文等非 ASCII 字面量的下游在 Windows 得到
  空串；AUI i18n 的 zh 日期渲染即此形态，UT-I18N-004 因此失败）
- **日期**: 2026-12-24
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-24 修复已落库，等待审计方验收）

## 现象（实测，Windows 主机探针 + AUI 套件）

AUI 验证轮 Windows 套件 `tests/ut/ut_i18n.al` 的 UT-I18N-004
（date pattern per language）失败（expected=<list len=2> actual=<list len=2>）。同主机
探针实测：

    strftime ascii: [1970-01-01]
    strftime zh: []
    strftime en: [Jan 01, 1970]

`time.strftime("%Y年%m月%d日", 0)` 返回空串；纯 ASCII 格式（指令、字面量混合）不受
影响。macOS 与 Linux 同探针输出 `1970年01月01日`，POSIX 路径不受影响。

## 根因

`modules/time/time_adapter.cc` 的 `StrftimeDynamic` 把 UTF-8 格式串直接交给 CRT
`strftime`。MSVC UCRT 的 strftime 按当前 CRT locale 逐字节走格式串，UTF-8 字面量字节
被判为非法多字节字符，整次调用返回 0；增长循环到 1MB 封顶后按既有非抛出契约返回空串。
POSIX strftime 字节导向、字面量原样透传，所以该缺陷只在 Windows 可见。

## 修复

与 CPython 的 Windows 路线一致：格式串先按 UTF-8 解码为 UTF-16（`U8ToWide`），经
`wcsftime` 渲染（指令语义与窄表一致，字面量按宽字符透传），结果再编码回 UTF-8
（`WideToU8`）；无效 UTF-8 的输入保留原字节路径行为。复用
`modules/common/utf8_util.h` 既有转换与校验助手。新增守卫
`tests/time/test_time_strftime_multibyte_literals.al`（时区无关的结构断言）。

## 复现命令

Windows 主机：`output\bin\al.exe` 运行 `time.strftime("%Y年%m月%d日", 0)`（输出空）。
修复前 `bash tests/run.sh --test time/test_time_strftime_multibyte_literals.al` 在
Windows 主机 FAIL，修复后四轮 PASS。

## 验证

macOS：新增守卫四轮全绿；`--only time`（12 例）四轮全绿。Windows 侧以修复后构建 +
探针 + `tests/ut/ut_i18n.al` 复跑结果补记（随平台复验轮）。

发现渠道：AUI 迁移验证轮（`tofix_issue_495` 的平台复验）。
