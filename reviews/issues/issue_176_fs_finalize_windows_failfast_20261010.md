# Issue #176: [gc mem_suite/fs] Windows fs_finalize churn（反复创建并丢弃对象）崩溃（fail-fast 0xC0000409）

- **分类**: fs/内存安全（Windows 专属崩溃）
- **风险**: 中高（mem_suite 判定 FAIL + 同名 UT FAIL_CRASH；Windows 的 churn 测试路径不可用）
- **日期**: 2026-10-10
- **状态**: resolved（2026-12-21 开发方对齐台账：`summary.md` 记为已修复，提交 `67cc4b4d`，Windows 构建主机上两次复测通过）。原状态记录：open → 观察收敛（2026-10-28 Windows 主机复测：GC 批次（#204/#206/#191 统一释放/批量裁定系列）合入代码树后的全套 mem_suite 中 fs_finalize 未复现。该用例不在失败清单，套件仅余 #220 的 FAIL_LEAK 判据。0xC0000409 崩溃随释放侧工作完成而消失的可能性高，但缺少受控 A/B（pre/post 两棵树同跑），不能定论“已修”；本单降级为“待确认收敛”，A/B 与 #220 专项同会话执行）

## 现象（win-host，Win11/MSVC release，HEAD 代码 = `1ff8d2f`，binary 2026-10-10 14:47）

- 全量 `tests/run.ps1` 三轮（main 1130 / single 1114 / stress 247）中 `GC Memory Suite: FAIL`：
  `[fs_finalize] running ... FAIL_CRASH (Process crashed (return code -1073740791), samples=1980)`
- 同名 C++ UT 同判：`fs_finalize: FAIL_CRASH (Process crashed (return code -1073740791))`
  （0xC0000409 = STATUS_STACK_BUFFER_OVERRUN / MSVC fail-fast，常见于 abort()/__fastfail 或
  /GS cookie 命中）
- 其余 28 个 mem_suite 用例 PASS；`fs_finalize` 跑了 1980 个采样后才崩。这不是即时崩溃，
  而是 churn 过程中某一刻触发。

## 复现

```
ssh <windows-host>
cd /d <checkout>
tests\gc\mem_suite\run.ps1   # 或全量 tests\run.ps1，fs_finalize 单例 FAIL_CRASH
```

## 归因方向（未定位）

- fs 终化路径（异步上下文孤儿扫除问题族，#63/#127 域）在 Windows 的 abandon/teardown
  分支。#127（`1b5b4902`，放弃型停泊保持 registry pin + 迟到完成消费）之后，fs 路径未在
  Windows 跑过 mem_suite（历史 Windows 轮均为聚焦类别，不含 mem_suite），本例是该路径
  首次暴露。
- fail-fast 形态提示堆损坏被 /GS 或 fastfail 路径捕获；需要 WinDbg + fail-fast 断点
  专项会话定位。macOS ASan/LSan 全绿，Linux 权威验证 0 泄漏，属平台差异。

## 影响范围

- 阻断 Windows mem_suite 验证判定（29 用例套件单例 crash）。
- macOS/Linux 无复现；#63（泄漏收尾）与 #127（晚到完成）的验收证据不受影响。
