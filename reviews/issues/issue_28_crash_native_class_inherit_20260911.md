# Issue #28: 普通类继承原生类在编译期 SEGFAULT（应显式报错）

- **分类**：编译器崩溃（类继承 × 原生类）
- **风险等级**：高（进程段错误，无任何诊断信息）
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项闭环；实现修复或 SPEC 刷新已完成，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §A1

## 现象

仅定义一个继承原生类的普通类即触发段错误：

```al
class MyErr(Exception) {}
```

实测（基线 `78cdcb41`）：exit 139（SIGSEGV），无编译诊断、无运行时错误。

## 复现

```bash
printf 'class MyErr(Exception) {}\n' > /tmp/c1.al && ./output/bin/al /tmp/c1.al
# 段错误，EXIT=139
```

## 源码证据

- `lang/c/compiler/compiler.cc:7640` — 原生类基类的 `classCodeIndex` 被设为哨兵 `static_cast<size_t>(-1)`（"Sentinel: no Code entry for native classes"）。
- `lang/c/compiler/compiler.cc:6401-6402` — 含原生基类的子类处理路径（"Native class path: info.classCodeIndex == static_cast<size_t>(-1) sentinel."）附近对该哨兵解引用/用作数组下标，导致段错误。
- SPEC §7.11（3114 行区段 @审计时）仅写"普通类目前暂时无法继承原生类（待支持）"，未说明失败形态。

## 危害

- 用户按 SPEC 措辞尝试继承 `Exception` 等原生类（这是错误处理子类化的自然需求）即触发进程崩溃，且无任何诊断输出，失败表现完全不可接受。
- SPEC 的"待支持"措辞暗示是功能缺口，实际是崩溃缺陷。

## 修复方案建议（供开发者合入）

1. `CompileClass` 处理基类解析时先检查 `baseInfo.classCodeIndex == static_cast<size_t>(-1)`（原生基类），是则报编译错误（如 `class 'X' cannot inherit native class 'Exception' (not supported yet)`），不进入方法表复制路径。
2. SPEC §7.11 同步改为"编译期报错"措辞。
3. 守卫测试：`class MyErr(Exception) {}` 期望 exit 1 + 明确错误消息；正向回归：普通类继承普通类不受影响。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`（BC12 §7.11 措辞部分归 issue #36）
