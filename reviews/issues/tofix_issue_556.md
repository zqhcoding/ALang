# tofix_issue_556 — 跨平台构建断裂修复（os/pty 适配器 + Linux argp 重复 case）（#556）

- **状态**: tofix（2026-12-23 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_556_windows_msvc_os_adapter_break_20261223.md`

## 根因

verification-runtime 批次的三处平台断裂：`BuildSpawnArgv` 加参后 Windows 调用点漏改；
os/pty 两处新增环境过滤把 `std::string` 传给仅接受 `const char *` 的 `U8ToWide`；新增短
键 66 与既有 `case 'B'`（'B' = 66）在 Linux-only 的 argp switch 里重复。macOS 走字符串键
解析器分支，三处全部本机不可见。

## 修复内容

- `modules/os/os_adapter_win.cc` 的 `BuildSpawnArgv` 调用补齐 `"spawn", false`。
- `modules/os/os_adapter.cc` 三处补 `.c_str()`；`modules/pty/pty_adapter_win.cc` 四处
  补 `.c_str()`（注：pty 四处最初被记为已随本单合入，实际漏改，Windows 验证轮构建复现
  同型 C2664 后补交——修复记录与验证轮的先后以此为准）；`utf8_util.h` 不加重载。
- `lang/cli/options.cc` 的 `ignore-options-env` 短键 66 → 77（选项表与 switch 两处），
  其余 62-76 与全部既有字符 case 比对无冲突。

## 守卫

无新增守卫（编译期断裂；Linux/Windows 验证轮的构建 RC 即守卫）。

## 验证记录（2026-12-23）

- macOS `--only os` 与 `--only cli` 三轮全绿；`output/bin/al --help` 仍 advertise
  `ignore-options-env`（重编号后选项可达）。
- Linux 侧：argp 重复 case 修复后验证轮构建 RC=0（718d51f82 轮，补记中）。
- Windows 侧：os 修复后仍 BUILD_RC=1（pty 四处漏改被轮次暴露），pty 补交后以新验证轮
  构建 RC=0 为准。
