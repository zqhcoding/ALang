# 556 — [构建/高] 上游 verification-runtime 批次引入跨平台构建断裂（os/pty 适配器与 Linux argp 重复 case）

- **分类**: 构建（原生模块适配器 MSVC 编译 + Linux argp 选项解析）
- **风险**: 高（Windows 与 Linux 验证轮自该批次起无法产出二进制；macOS 不受影响）
- **日期**: 2026-12-23
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-23 修复已落库，等待审计方验收）

## 现象（实测，Windows 主机与 Linux 主机验证轮构建日志，7362c75d3 树）

verification-runtime 批次（`fd7874038`/`1d9ac5029` 等）引入三处断裂，全部只在非 macOS
平台可见：

1. Windows MSVC（build.ps1 BUILD_RC=1，`modules/os`）：
   `os_adapter_win.cc(589) error C2660: "BuildSpawnArgv": 函数不接受 4 个参数`；
   `os_adapter.cc(2928/2934/2935) error C2664: "U8ToWide(const char *)" 无法接受
   std::string`。根因：批次给 `BuildSpawnArgv` 追加 `what`/`allowEmpty` 参数
   （os_adapter.h:23，POSIX 调用点已同步）但 Windows 专属实现 `OsSpawnWin` 漏改；新增
   环境过滤代码把 `std::string` 传给只接受 `const char *` 的 `U8ToWide`
   （modules/common/utf8_util.h:37，无重载）。
2. Windows MSVC（同轮，`modules/pty`）：`pty_adapter_win.cc(391/397/398/494)` 同型
   C2664——同批次给 pty 适配器新增的环境过滤代码犯了同样的 U8ToWide 形参错误。
3. Linux GCC（build.sh BUILD_RC=2，`lang/cli/options.cc:1180`）：
   `error: duplicate case value`——`case 66:`（verification 批次新增的
   `ignore-options-env` 短键）与既有 `case 'B':`（'B' = 66）冲突。该 switch 在
   `#if defined(_WIN32) || defined(__APPLE__)` 的 #else 分支里（options.cc:637/943），
   **只在 Linux 编译**；macOS/Windows 走字符串键解析器 `GetOptionsWin`，所以两平台本机
   构建全绿不可见。

三处同根：批次未做 Linux/Windows 平台构建验证（与 #300/#170 同类的平台构建断裂）。

## 修复

- `os_adapter_win.cc:589`：`BuildSpawnArgv` 调用补齐 `"spawn", false`（与 POSIX 站点
  os_adapter.cc:3089 的 os.spawn 语义一致）。
- `os_adapter.cc:2928/2934/2935` 与 `pty_adapter_win.cc:391/397/398/494`：`std::string`
  实参补 `.c_str()`，与文件内既有调用点形态一致（utf8_util.h 不加重载）。
- `lang/cli/options.cc`：`ignore-options-env` 的短键 66 → 77（选项表 options[] 与
  ParseOption 的 switch case 两处），避开 `'B'`。短键 62-65/67-76 当时只与 switch 里的全部既有
  字符 case（b/B/c/f/j/l/o/p/r/s/t/v/V）比对，结论记为无其它冲突。这个结论不完整：短键 65
  （`verify-control`）与 `'A'`（65）在 `kCapabilityKeys` 的前置分发循环里冲突，该冲突在 #559 中
  修复（65 → 78）。2026-12-24 在树 `da2872313` 上对选项表做键值查重：81 个带键选项的键值互不
  相同；数值键 67 到 78 与大写字母的编码区间重合，其中只有 `'A'` 与 `'B'` 被用作字符键。

## 复现命令

Windows 主机：`powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1`（os/pty
两个 vcxproj 的 C2660/C2664）。Linux 主机：`bash build.sh`（options.cc duplicate case）。

## 验证

macOS `--only os`、`--only cli` 三轮全绿（argp 分支 macOS 不编译，重编号以 `--help` 输出
advertise 与 cli 类目回归佐证）。

Linux 与 Windows 以验证轮的构建结果为准：

- Linux：短键修复后的验证轮（变基前的提交 `718d51f82`）构建 RC=0；2026-12-24 在变基后的树
  `da2872313` 上全量构建 RC=0。
- Windows：os 修复后的一轮构建仍为 RC=1（pty 四处漏改），pty 补交后的验证轮（变基前的提交
  `2edb765d8`）构建 RC=0；2026-12-24 在变基前的树 `4185eecbe` 上构建 RC=0。

状态改为 tofix：修复已落库，等待审计方验收。
