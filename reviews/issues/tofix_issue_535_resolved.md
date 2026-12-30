# tofix_issue_535 — eval 向调用方 env 字典写入 c_str 截断的影子键

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-20 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_535_eval_env_nul_shadow_keys_20261219.md`

## 根因

两段链：读入侧 `addDictEntries` 以 `key.GetString()->c_str()` 构造帧名表键（隐式
`std::string(const char*)` 截断，NUL 前缀键坍缩成 ""）；写回侧 `SyncNamesToDict`
把帧名逐个 Intern 进调用方字典——env 契约（读入不写出）之外，键路径同样截断。

## 修复（`lang/c/vm/core/eval.cc`）

1. **读入键长度保全**：帧名表键改 `std::string(data.data(), data.size())`——NUL
   前缀键在 eval 帧内保持可区分。
2. **写回按 isEval 门控**：exec 保留写回（既有的 exec 契约：赋值落入 env 字典，
   `test_eval_complex.al` 第 24 组钉住）；eval 的环境只读——帧名字随帧消亡，调用方
   字典零写入（影子键与普通键都不再写入）。`SyncNamesToDict` 本体保留（exec 路径
   仍用），其键路径本就按 std::string 全长 Intern（#409 修复面）。

## 守卫

`tests/basic/test_eval_env_purity.al`（审计方守卫，未改动）：NUL 前缀键 + 普通键两段
断言全过。

## 验证记录（macOS arm64，release 构建，2026-12-20）

- 守卫修复前 RED（2 → 3），修复后 PASS。
- 既有 exec 契约回归：`test_eval_complex.al` 全部 24 组直跑通过（含 exec 写回组）；
  basic、builtin 类目聚焦套件 `--fresh` 六轮全绿。

## 平台维度（2026-12-20，Windows 实机轮）

Windows 主机（MSVC x64，bundle b3）守卫直跑：`test_eval_env_purity.al` PASS、
`test_eval_complex.al`（含 exec 写回契约 24 组）随类目轮通过（basic 类目聚焦 Windows
臂在本轮未单独跑全类目，复杂契约组直跑见 run_b3 日志）；O-5 文案面无平台差。

## 审计方验收记录（2026-12-30）

审计方守卫 `tests/basic/test_eval_env_purity.al` 直跑通过；相邻缺陷 eval/exec 代码串 NUL 截断另立 #588。
