# Issue #62: sys 模块初始化路径 strdup 字符串无释放——每次 import sys 泄漏（门禁全量首跑暴露）

- **日期**: 2026-09-15
- **状态**: resolved（2026-09-16 审计方验收通过，见 `tofix_issue_62_resolved.md`——SysExecutablePath 免 strdup 中转 + 家族审计独立出 #63）
- **严重度**: 低-中（39B+/次 × 每个 import sys 的程序；行为层面无损）
- **类别**: 原生模块资源生命周期（sys 模块 × ApiMakeString 所有权）
- **发现途径**: 泄漏门禁并入 harness 默认判定后的首次全量跑（844 主套件 131 失败 + SPEC 357 中 13 失败，失败全集 = 直接或经 stdlib 导入 sys 的测试）

## 现象（LSan 实测，Linux ASan 构建）

```
Direct leak of 39 byte(s) in 1 object(s) allocated from:
    #1 ApiMakeString(...)            lang/c/vm/module_api.cc:348  (strdup)
    #2 SysExecutable(...)            modules/sys/sys_adapter.cc:118
    #3 SysPath(...)                  modules/sys/sys_adapter.cc:153
    #4 LangModuleInit(...)           modules/sys/sys_module.cc:35
    #5 VM::InstImportNativeModule    lang/c/vm/vm.cc:16555
```

触发链：任意测试/程序 `import sys`（或经 stdlib 传递，如 `import logging` →
`logging.al:14 import sys`）→ sys 原生模块 init 即泄漏。实测 `tests/functions/
test_keyword_args.al`（`import logging`）rc=1 + 39B；release 构建行为层面 rc=0 无损。

## 根因

`SysPath`（sys_adapter.cc:153）在 AL_PATH 未设置时调用 `SysExecutable` 取 exe 相对
lib 目录：`SysExecutable` 内 `api->MakeString(buf)`（module_api.cc:348 strdup）返回
的 `strVal` 仅被 `std::string exeDir(...)` 临时取用即丢弃——**strdup 所有权无任何
路径接管**（模块侧未保存、未 free，VM 侧不知情）。`LangModuleInit` 每次 import
执行一次 → 每 import sys 泄漏 39B。

## 为何历次验证未暴露

- 698 语料审计时（18f001eb 树）sys SPEC 实现（`7ee5240d`）尚不在树中/未触发；
- macOS 无 LSan；release 构建行为层面 rc=0；
- 泄漏门禁并入默认判定后的**首轮全量**（本次）即被捕获——门禁设计目标达成。

## 复现测试用例

- `tests/functions/test_keyword_args.al`（既有测试即复现：Linux `build.sh -A` 后
  直接运行，stderr 出现 LSan 报告）
- 期望终态：门禁全量 844+357 全绿（无需白名单）。

## SPEC 引用

- §21.3（strVal 所有权契约）/ §12.3 sys 模块（MakeString 返回值的释放责任未定义）

## 修复建议（供开发方裁量）

1. `SysPath` 内对 `SysExecutable` 返回的 `strVal` 在使用后 `free`（若 ApiMakeString
   契约是「调用方接管」）；或
2. `SysExecutable` 改用栈上 std::string 组装、免 strdup 中转（若契约是「VM 释放、
   native 不得 free」则必须改此路）；同时核对 `SysPath` 其余 MakeString 调用点
   （:153 路径列表构建）是否有同族中转。
3. 顺带核对其它原生模块 init 路径的 MakeString/MakeDataString 是否存在同族
   「模块 init 期分配、无人接管」面（socket #61 同族思想：init 期原生分配必须有
   释放路径）。
