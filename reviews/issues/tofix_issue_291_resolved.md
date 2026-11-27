# tofix_issue_291: resume_free UT 桩补 SetAttr（修复档案）

- **对应工单**: `reviews/issues/issue_291_resume_free_stub_setattr_20261116.md`
- **开发方修复**: `6aa3e9d82`（2026-11-17，`test(ut): give the resume_free stub a SetAttr writer`）
- **审计方验收**: 2026-11-20

## 根因

`68a33f5e`（2026-11-16 pty teardown 批）在 PtyRead 恢复路径头部新增
`api->SetAttr(api, api->namespaceObj, "__readCtx", api->MakeVoid())` 注销写点；
`tests/ut/resume_free/test_resume_free.cc` 的 MakeStubApi 桩历来没有实现
`SetAttr` 函数指针。`PtyResumeErrorCase` 驱动 pty.read 错误恢复分支时，
空函数指针调用跳到零页（pc=0 SEGV）。原因是修复提交的配套测试桩没有同步更新。

## 修复内容

MakeStubApi 桩补 `SetAttr` 实现（no-op 写点；恢复路径上的 `__readCtx`
注销不需要实际行为语义）。

## 验证记录

- **开发方自验**: 2026-11-17 随提交批次验证（UT 段恢复通过）。
- **审计方验收（2026-11-20，macOS arm64，HEAD `4f6573c71`）**:
  按 run.sh 同等命令行独立编译（`-fsanitize=address` + adapter 源集）直跑：
  rc=0，输出 `PASS: resume-path free contract (15 cases)`；
  修复前形态为 pc=0 SEGV（见工单观测节）。pty 契约守卫与套件不受影响。
