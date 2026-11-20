# Issue #291 — [tests/ut] resume_free UT 桩缺 SetAttr：68a33f5e 在 PtyRead 恢复路径新增 __readCtx 注销写点后，pty.read 错误恢复分支空函数指针调用 SEGV

- **分类**: 测试基建（UT 桩完备性 × pty 恢复路径契约）——UT 崩溃
- **风险**: **低**——仅影响 `tests/ut/resume_free`（UT 段一项红）；生产路径无涉
  （SetAttr 在真实模块 api 上非空）。属修复提交的配套测试桩未同步——
  `68a33f5e`（2026-11-16 pty teardown 批）为对称写侧在 PtyRead 恢复路径头部新增
  `api->SetAttr(api, api->namespaceObj, "__readCtx", api->MakeVoid())`，而 UT 桩
  （MakeStubApi）历来未实现 SetAttr——测试文件头注释明言「needs a fuller api stub,
  so only write is driven here」，但该注释防御的是 os.spawn 分支；pty.read 的
  恢复分支自 `68a33f5e` 起也走 SetAttr 了。
- **日期**: 2026-11-16（蓝军审计轮 UT 段发现）
- **状态**: **resolved（2026-11-17 红方修复 `6aa3e9d82`；2026-11-20 蓝军验收）**。
  修复 = MakeStubApi 桩补 SetAttr（no-op 写点）。蓝军验收：ASan 同等编译
  直跑 `tests/ut/resume_free` rc=0、`PASS: resume-path free contract (15 cases)`
  （修复前 pc=0 SEGV）。档案 `tofix_issue_291_resolved.md`。

## 观测行为（实测，2026-11-16 本机 macOS arm64，UT 按 run.sh 同等 ASan 编译）

`tests/ut/resume_free`（套件 UT 段 rc 非 0；直跑同面）：

```
==NNNN==ERROR: AddressSanitizer: SEGV on unknown address 0x000000000000 (pc 0x000000000000 ...)
==NNNN==Hint: pc points to the zero page.
    #0 0x000000000000  (<unknown module>)
    #1 0x000100e523c0 in (anonymous namespace)::PtyResumeErrorCase(LangModuleApi*, NativeFn, char const*)+0x164
    #2 ... main+0x1c0
```

pc=0 的空函数指针调用：`PtyResumeErrorCase(api, PtyRead, "pty.read: poll failed")`
驱动 `PtyRead` 恢复路径 → `api->SetAttr(...)`（桩中为空指针）→ 调用即跳零页。
`MakeVoid` 桩已实现（line 114），缺的是 `SetAttr`（rg 全文无 `api->SetAttr =`）。

## 影响

- UT 段 resume_free 红 → 全量门禁 UT 段非绿；pty 恢复契约（close-vs-inflight-read
  的 UT 维度）失去执行面。属 #287 修复批的连带测试面缺口（该批绿门禁范围
  `--only pty,coroutine,socket` 不含 UT 子套件，未覆盖）。

## 修复方向（蓝军）

`MakeStubApi()` 补 `api->SetAttr`（no-op stub：记录/吞掉写点即可——恢复路径的
`__readCtx` 注销写点无需行为语义）+ 若桩对象缺 `namespaceObj` 一并置空安全
（SetAttr 桩容忍 null obj）。验收 = resume_free UT 直跑 rc=0 ×（套件 UT 段绿），
pty 契约守卫与套件不受影响。

## 复现命令

```bash
# 按 run.sh 同等编译（ASan + adapter 源集）后直跑；或
bash tests/run.sh --with-suites   # UT 段 resume_free ✗ FAIL
```

## 复现测试用例

- 即 `tests/ut/resume_free/test_resume_free.cc`（`PtyResumeErrorCase` pty.read 分支）；
  修复 = 桩补 SetAttr 后该 UT rc=0。

## SPEC 引用

SPEC §21.6（模块 API 所有权/恢复路径契约）；§12.3.11（pty close/read 语义）。

## 源码证据

- `modules/pty/pty_adapter.cc` PtyRead 恢复路径（`68a33f5e` 新增 SetAttr 注销写点）；
- `tests/ut/resume_free/test_resume_free.cc` MakeStubApi（无 SetAttr 实现）。
