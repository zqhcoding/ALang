# Issue #358: [array·高] arange 无元素上限 + double→size_t UB 转换 + 不查配额；构造/apply 抛出路径泄漏

- **分类**: array 模块（资源与异常安全）
- **风险**: 高（`arange(0, 2e9)` 预留 16GB 并循环 20 亿次 → 长时间占内存/CPU；越界 double 转换为 UB；回调抛出泄漏整块原生内存）
- **日期**: 2026-11-30
- **状态**: resolved（2026-11-30。修复：arange 的 raw 比率在 size_t 转换前校验（NaN/inf/超上限 → ValueError，杜绝平台相关的饱和转换）；元素数与 heap 配额对账（`GetQuota("heap")`，count×8 字节超顶即拒）；apply 全路径异常安全（clone unique_ptr 化 + 回调 try/catch 释放 LangFuncRef 后重抛）。守卫 `tests/array/test_array_param_safety.al` 第 2/3/4 段（NaN 比率、超上限、--max-heap 子进程配额、抛异常回调连打两轮）；array 焦点回归绿。RSS 不增长断言以 throw 路径唯一释放点守卫替代（进程级 RSS 噪声大））

## 现象

arange：`count = static_cast<size_t>(ceil((stop-start)/step))`（raw 超出 size_t/inf/NaN 相邻值时 UB：arm64 饱和到 SIZE_MAX → length_error，x86 转出哨兵值），无元素数上限，不查 `GetQuota("heap")`。`new NdArray` 后 reserve/resize/assign 抛出（bad_alloc 转为 RuntimeError）即泄漏数组；`apply` 的用户回调抛出泄漏 rows×cols 缓冲与 `LangFuncRef`（无 try/catch、无 RAII）。

## 影响

资源耗尽型挂死/慢化；每次回调异常泄漏原生内存（rc 模式 GC 不可见）。

## 修复方向

count 计算先做范围校验（NaN/inf/超上限 → ValueError）；查 heap 配额；构造与 apply 全路径 RAII（unique_ptr 或 try/catch 释放）。守卫：arange 越界/NaN/inf 参数负向；apply 回调抛异常循环 N 次后进程 RSS 不增长。
