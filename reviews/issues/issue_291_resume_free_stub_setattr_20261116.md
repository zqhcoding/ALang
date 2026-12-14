# Issue #291: [tests/ut] resume_free UT 桩缺 SetAttr：68a33f5e 在 PtyRead 恢复路径新增 __readCtx 注销写点后，pty.read 错误恢复分支空函数指针调用 SEGV

- 分类: 测试基建：UT 桩的完备性与 pty 恢复路径契约。表现为 UT 崩溃。
- 风险: 低。只影响 `tests/ut/resume_free`（UT 段一项失败），不涉及生产路径
  （SetAttr 在真实模块 api 上非空）。原因是修复提交没有同步配套的测试桩：
  `68a33f5e`（2026-11-16 pty teardown 批）为了对称，在写侧的 PtyRead 恢复路径开头新增
  `api->SetAttr(api, api->namespaceObj, "__readCtx", api->MakeVoid())`，而 UT 桩
  （MakeStubApi）一直没有实现 SetAttr。测试文件头的注释写着「needs a fuller api stub,
  so only write is driven here」，但那句话针对的是 os.spawn 分支；从 `68a33f5e` 开始，
  pty.read 的恢复分支也会调用 SetAttr 了。
- 日期: 2026-11-16，审计轮在 UT 段发现。
- 状态: resolved。2026-11-17 开发方修复 `6aa3e9d82`，2026-11-20 审计方验收。
  修复内容是给 MakeStubApi 桩补上 SetAttr（no-op 写点）。审计方验收：用与 ASan
  相同的编译方式直接运行 `tests/ut/resume_free`，rc=0，输出
  `PASS: resume-path free contract (15 cases)`（修复前是 pc=0 SEGV）。档案见
  `tofix_issue_291_resolved.md`。

## 观测行为（实测，2026-11-16 本机 macOS arm64，UT 按 run.sh 同等 ASan 编译）

`tests/ut/resume_free` 在套件 UT 段返回非 0；单独直接运行也是同样结果：

```
==NNNN==ERROR: AddressSanitizer: SEGV on unknown address 0x000000000000 (pc 0x000000000000 ...)
==NNNN==Hint: pc points to the zero page.
    #0 0x000000000000  (<unknown module>)
    #1 0x000100e523c0 in (anonymous namespace)::PtyResumeErrorCase(LangModuleApi*, NativeFn, char const*)+0x164
    #2 ... main+0x1c0
```

pc=0 的空函数指针调用：`PtyResumeErrorCase(api, PtyRead, "pty.read: poll failed")`
驱动 `PtyRead` 的恢复路径，路径里调用 `api->SetAttr(...)`，而桩里这个指针是空的，
调用就跳到零页。
`MakeVoid` 桩已实现（line 114），缺的是 `SetAttr`（rg 全文无 `api->SetAttr =`）。

## 影响

- UT 段的 resume_free 失败，全量验证 UT 段因此不绿。pty 恢复契约（close 与进行中的
  read 之间的竞态）在 UT 维度不再被执行到。这是 #287 修复批连带的测试覆盖缺口：
  那一批的绿验证范围
  `--only pty,coroutine,socket` 不含 UT 子套件，所以没有覆盖到。

## 修复方向（审计方）

`MakeStubApi()` 补 `api->SetAttr`：桩实现只需要记录或者忽略这次写点，恢复路径的
`__readCtx` 注销写点不需要真正的行为语义。如果桩对象还缺 `namespaceObj`，一并
做空值安全处理（SetAttr 桩要能容忍 null obj）。验收标准是 resume_free UT 直接运行
rc=0，并且套件 UT 段通过；pty 契约守卫与套件其余部分不受影响。

## 复现命令

```bash
# 按 run.sh 同等编译（ASan + adapter 源集）后直跑；或
bash tests/run.sh --with-suites   # UT 段 resume_free ✗ FAIL
```

## 复现测试用例

- 即 `tests/ut/resume_free/test_resume_free.cc`（`PtyResumeErrorCase` 的 pty.read 分支）；
  桩补上 SetAttr 之后，该 UT 的返回码为 0。

## SPEC 引用

SPEC §21.6（模块 API 所有权、恢复路径契约）；§12.3.11（pty close/read 语义）。

## 源码证据

- `modules/pty/pty_adapter.cc` 的 PtyRead 恢复路径（`68a33f5e` 新增 SetAttr 注销写点）；
- `tests/ut/resume_free/test_resume_free.cc` 的 MakeStubApi（没有 SetAttr 实现）。
