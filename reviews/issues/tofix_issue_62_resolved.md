# tofix Issue #62 resolved: sys init 路径消除无主 strdup 中转

- **红方修复**: 2026-09-15（commit `f82351a7`）
- **对应 issue**: `issue_62_sys_init_strdup_leak_20260915.md`
- **状态**: resolved（2026-09-15 蓝军验收：门禁全量下 sys 族 0 泄漏）

## 根因

`SysPath` 经 `SysExecutable` → `api->MakeString(buf)`（strdup）取 exe 路径仅作
native 内部使用（`std::string exeDir(...)` 临时取用即弃），MakeString 缓冲区无
所有权接管路径——每次 `import sys`（含经 stdlib 传递）泄漏 39B。

## 修复内容

| 文件 | 变更 |
|---|---|
| `modules/sys/sys_adapter.cc` | 抽出 `SysExecutablePath()` 返回 `std::string`（纯 C++ 值，三平台分支）；`SysPath` 内部只读该值、**不再经过 MakeString**；`SysExecutable`（真正返回给 VM 的 API）以 owned `MakeString` 包装 `SysExecutablePath().c_str()` |

由此确立并写入 SPEC §21.6 的所有权纪律：**不交给 VM 的值不过 `MakeString`**——
MakeString 缓冲区受调用作用域追踪（转换即移交 / 调用末扫除），但内部值应当用
`std::string`（异常路径绕过扫除，见 #63）。

## 验证记录（Linux ASan + 泄漏门禁，2026-09-15）

1. 门禁全量下 sys 族 0 泄漏（修复前任意 import sys 测试 39B）。
2. `tests/sys/`、`tests/functions/test_keyword_args.al`（经 logging 传递触发面）
   门禁下干净。
3. 全量门禁套件的残余失败全数归因 #63（fs/json/http 错误抛出路径同族），非本单
   范围。
