# tofix_issue_562 — Windows time.strftime 多字节字面量返回空串修复（#562）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-24 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_562_time_strftime_windows_multibyte_20261224.md`

## 根因

`StrftimeDynamic` 把 UTF-8 格式串直接交给 Windows CRT `strftime`，UCRT 按当前 CRT
locale 校验多字节字符，UTF-8 字面量被判非法导致整次调用返回 0，增长循环封顶后按非抛出
契约返回空串。POSIX strftime 字节导向透传字面量，仅 Windows 可见。

## 修复内容

- `modules/time/time_adapter.cc`：Windows 且格式串为合法 UTF-8 时改走
  `StrftimeDynamicWide`——`U8ToWide` 解码格式串、`wcsftime` 渲染（同一增长循环与 1M
  封顶）、`WideToU8` 编码回 UTF-8；无效 UTF-8 输入保留原字节路径。指令语义与窄表一致
  （CPython 同路线）。
- 复用 `modules/common/utf8_util.h` 既有 `U8ToWide`/`WideToU8`/`IsValidUtf8`，未新增
  转换代码，未改注册表与函数签名。

## 守卫

`tests/time/test_time_strftime_multibyte_literals.al`：字面量透传、指令与多字节字面量
混排（与同一时间戳的 ASCII 渲染比对）、zh 日期形状、纯 ASCII 字面量混排，全部时区无关
断言。

## 验证记录（2026-12-24）

- macOS：新增守卫四轮 PASS；`--only time`（12 例，含既有 strftime/strptime 守卫）四轮
  全绿。
- Windows 构建机：增量构建 RC=0；`tests/run.ps1 -Only time` 四轮 12/12（含新守卫）；探针
  `time.strftime("%Y年%m月%d日", 0)` 返回 `1970年01月01日`（修复前空串）；下游 AUI 的
  `tests/ut/ut_i18n.al` 复跑 passed=38 failed=0（修复前 37/1，UT-I18N-004 即本案现象）。
- Linux 构建机：增量构建 RC=0；`--only time` 四轮 12/12（POSIX 路径不变，守卫同样通过）。

## 审计方验收记录（2026-12-30）

守卫 `tests/time/test_time_strftime_multibyte_literals.al` 在 Windows 构建主机上直跑通过，macOS 上通过。
