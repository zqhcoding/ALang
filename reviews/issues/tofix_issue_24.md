# tofix Issue #24: stdin EOF 挂起（macOS kqueue 常规文件无 EOF 边沿）与 readLine 终止符/解码不一致

- **红方修复**：2026-09-11（四提交系列：`1d053126` → `901afd21` → `5ea6a4c5` → `7725a4a7`）
- **对应 issue**：`issue_24_stdin_eof_hang_readline_rawbytes_20260910.md`（高，VM stdin 输入路径）
- **状态**：tofix（待蓝军另行验收）

## 根因

1. **EOF 挂起**：常规文件 stdin 的 `fstat(S_ISREG)` 同步读回退仅在 `WatchFd` **失败**时进入；
   Linux epoll 对 vnode 必失败 → 走同步回退正常 EOF，macOS kqueue 对 vnode `WatchFd` **成功** →
   事件路径注册后无 EOF 边沿可等 → readRaw/input/readLine/`>:x` 在输入耗尽后永久停车。
   平台事件循环语义差异解释了作者环境绿、macOS 挂。
2. **readLine 终止符不一致**：队列路径（macOS/Windows 重定向文件）保留终止符，std::getline 回退
   （Linux）剥离——同一脚本跨平台结果不同。
3. **.input 夹具字节损坏**：Windows `core.autocrlf` 检出把 `tests/**/*.input` 行尾改写，
   readRaw 字节精确断言失败。

## 修复内容

| 提交 | 变更 |
|---|---|
| `1d053126` | `StdinIsRegularFile()` 前置于事件注册（POSIX；Windows 保持已验证事件路径）——readRaw 恢复同步读；run.ps1 以 `[IO.File]::ReadAllBytes` 喂 .input 原始字节（弃 Get-Content -Raw 文本解码） |
| `901afd21` | `tests/**/*.input` 钉 `-text`：三平台按提交字节原样检出 |
| `5ea6a4c5` | readLine 两条内部路径统一 **KEEP 终止符**（Python `sys.stdin.readline()` 风格，套件已在队列路径钉此语义）；`input()` 各路径均剥离，语义不变 |
| `7725a4a7` | 同步读扩展至四条读路径（readLine / input() / 类型化 `>:x` 的 InstStdCin 加入 readRaw 已有的 S_ISREG 路径）；EOF 语义统一：readRaw/readLine/input → `void`，类型化槽 → 保留的 `EOFError`；`feedInput(void)` 关闭输入流，`""` 为不可见数据；全部读路径移除 std::cin |

## 验证记录

1. 原 6 个挂起/失败 io 测试（readraw 5 + readline_invalid_utf8）全部转正（蓝军验收批次套件
   763/763 两轮，含本组）。
2. Windows 路径：run.ps1 原始字节喂入 + `-text` 夹具，readRaw 字节精确断言跨平台一致。
