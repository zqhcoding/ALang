# 212 — [embed/c_api] alg 模块模式编译函数的第二次调用确定性 SIGSEGV（jit 函数模式无此病）

- **类别**：embed 宿主（pybind/apy）/ c_api 生命周期
- **风险**：**高**（apy 的 `@alg` 装饰器实际不可用于重复调用——任何模块模式嵌入宿主第二次进入即进程级崩溃；`@jit` 路径不受影响）
- **日期**：2026-10-27
- **状态**: resolved（2026-10-29 蓝军验收通过：修复 `19b9ce2a` 嵌入重入整体丢弃图执行器逐调用重建；状态行 2026-11-16 审计对齐）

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

- **确定性 3/3**（n=10 与 n=3000 同型；崩溃后无任何诊断输出）。
- **判别矩阵**：

| 形态 | 结果 |
|---|---|
| jit（alg=False）编译 ×1，调用 ×40 | 全绿 |
| jit 编译 ×2 | 绿 |
| alg 编译 ×1，调用 ×1 | 绿 |
| alg 编译 ×2，调用 ×1 | 绿 |
| **alg 编译 ×1，调用 ×2** | **call 1 SIGSEGV** |
| alg × AL_GC_CYCLE=0 | 同崩（排除环收集器） |
| alg × 无环垃圾/微型 n（无 GC 压力） | 同崩（排除 GC 交互） |

## 影响面

- apy `@alg` 装饰器（`compile(src, True, ...)`）的任何重复调用场景；模块级
  嵌入宿主的正常使用形态（编译一次、多次求值）。
- 崩溃零输出——宿主进程无诊断可循，下游排障成本高。

## 根因方向

`LANG_API_Compile` 的 alg 分支（`lang/c/vm/c_api.cc`）：模块模式首次调用后
存在未复位/未保持的每调用状态（模块对象生命周期、Run 上下文或 frame 状态
在首次调用结束时被拆解，第二次进入解引用失效件）。与 #199 的 teardown 面
（`SetEmbedTeardown`，已修复转绿）同域不同面：本面是**调用间重入**，
#199 是**进程退出**。

## 边界

- 存在于至少 090146ee（蓝军上轮验收基线，worktree 实构建验证）；更早边界
  未建立。
- 蓝军上轮 #199 验收的 embed canary 未覆盖 alg 重复调用（口径缺口，本单
  补上）；#199 本体判据（teardown 面、jit 面、环收集器默认化）不受本单影响。

## 复现

```bash
PYTHONPATH=build/py:py/python python3 <(见上最小脚本)   # 确定性 rc=139
```
