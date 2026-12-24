# tofix_issue_562 — Windows time.strftime 多字节字面量返回空串修复（#562）

- **状态**: tofix（2026-12-24 开发方修复完成，待审计方验收）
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
- Windows 侧：修复后构建 + 单测 + AUI `ut_i18n.al` 复跑结果随平台复验轮补记。
