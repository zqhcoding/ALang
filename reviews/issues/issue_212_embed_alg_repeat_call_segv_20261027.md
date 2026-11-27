# 212: [embed/c_api] alg 模块模式编译函数的第二次调用确定性 SIGSEGV（jit 函数模式无此问题）

- **类别**：embed 宿主（pybind/apy）/ c_api 生命周期
- **风险**：高。apy 的 `@alg` 装饰器实际上无法用于重复调用：任何模块模式嵌入宿主第二次进入
  即发生进程级崩溃。`@jit` 路径不受影响
- **日期**：2026-10-27
- **状态**: resolved（2026-10-29 审计方验收通过：修复 `19b9ce2a`，嵌入重入时整体丢弃图执行器，
  改为逐调用重建。状态行于 2026-11-16 审计对齐）

## 观测行为（实测，macOS arm64 M4，HEAD 9a275a52 构建）

```python
from _py import DALangPy_
d = DALangPy_.get_instance()
SRC = """def f(n):
  total = 0
  i = 0
  while i < n {
    total = total + i
    i = i + 1
  }
  return total
"""
d.compile(SRC, True, False)   # alg = True（模块模式）
print(d((3000,)))             # call 0: 4498500 ✓
print(d((3000,)))             # call 1: SIGSEGV（rc=139，零 stderr/traceback）
```

- 3/3 确定性复现。n=10 与 n=3000 表现一致；崩溃后无任何诊断输出。
- 判别实验矩阵：

| 形态 | 结果 |
|---|---|
| jit（alg=False）编译 ×1，调用 ×40 | 全部通过 |
| jit 编译 ×2 | 通过 |
| alg 编译 ×1，调用 ×1 | 通过 |
| alg 编译 ×2，调用 ×1 | 通过 |
| alg 编译 ×1，调用 ×2 | call 1 SIGSEGV |
| alg × AL_GC_CYCLE=0 | 仍然崩溃，可排除环收集器 |
| alg × 无环垃圾对象/微型 n（无 GC 压力） | 仍然崩溃，可排除 GC 交互 |

## 影响范围

- apy `@alg` 装饰器（`compile(src, True, ...)`）的任何重复调用场景；模块级
  嵌入宿主的正常使用方式（编译一次、多次求值）。
- 崩溃时零输出。宿主进程拿不到诊断线索，下游排障成本高。

## 根因方向

`LANG_API_Compile` 的 alg 分支（`lang/c/vm/c_api.cc`）：模块模式首次调用后
存在未复位或未正确保留的每调用状态。模块对象生命周期、Run 上下文或 frame
状态在首次调用结束时被拆解，第二次进入时解引用了已失效的对象。该问题与
#199 的 teardown 缺陷（`SetEmbedTeardown` 那一单，已修复并通过验收）同域，
但属于不同的代码路径：本单处理的是调用之间的重入，#199 处理的是进程退出。

## 边界

- 至少从 090146ee 起存在（审计方上轮验收基线，worktree 实际构建验证）；更早
  的引入点未查明。
- 审计方上轮 #199 验收的 embed canary（哨兵用例）未覆盖 alg 重复调用，本单
  补上这一验证覆盖缺口。#199 自身的判据（teardown 路径、jit 路径、环收集器
  默认启用）不受本单影响。

## 复现

```bash
PYTHONPATH=build/py:py/python python3 <(见上最小脚本)   # 确定性 rc=139
```
