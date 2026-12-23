# tofix_issue_556 — Windows MSVC os 适配器构建断裂修复（#556）

- **状态**: tofix（2026-12-23 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_556_windows_msvc_os_adapter_break_20261223.md`

## 根因

verification-runtime 批次给 `BuildSpawnArgv` 追加了 `what`/`allowEmpty` 参数并新增了传
`std::string` 给 `U8ToWide` 的环境过滤代码；POSIX 调用点全部同步，Windows 专属实现
`OsSpawnWin` 的调用点漏改，`U8ToWide`（仅 `const char *` 单签名）无 std::string 重载。
两处均为 MSVC 编译期错误，macOS 构建不含该 Windows 分支，本机全绿不可见。

## 修复内容

- `modules/os/os_adapter_win.cc` 的 `BuildSpawnArgv` 调用补齐 `"spawn", false`。
- `modules/os/os_adapter.cc` 三处新增调用补 `.c_str()`，与文件内既有形态一致；
  `utf8_util.h` 不加重载。

## 守卫

无新增守卫（编译期断裂；Windows 验证轮的构建 RC 即守卫）。

## 验证记录（2026-12-23）

- macOS `--only os` 三轮全绿（修复不涉及 POSIX 分支语义）。
- Windows 侧以修复后的验证轮构建 RC=0 为准，随下一轮补记。
