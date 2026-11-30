# Issue #357: [array·致命] 维度乘积溢出：0 尺寸分配 + 构造即越界写/后续访问越界

- **分类**: array 模块（构造参数校验）
- **风险**: 致命（`array.eye(4294967296)`：`(2^32)*(2^32)` mod 2^64 == 0 → 空 vector 上写 `data[0]` 立即崩溃/堆破坏）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P1 批次）

## 现象

`eye`/`identity`：`out->data.assign((size_t)n * (size_t)n, 0.0)` 后立即 `data[i*n+i] = 1.0`，n=2^32 时乘积回绕为 0，assign 分配 0 元素，循环写入空 vector 的 null data → SIGSEGV 写。`zeros`/`ones`/`full`/`zerosLike`/`onesLike` 同型：`rows*cols` 回绕后 shape 与存储失配（shape 报 [2^32,2^32]，存储 0 元素），后续 `.at/.trace/.T/.row` 全部越界。无任何乘积溢出检查，也无维度上限。

## 影响

构造即崩溃（eye）或构造成功后首个访问崩溃（zeros 族）；无诊断。

## 修复方向

乘法用溢出检查（__builtin_mul_overflow 或分步检查），溢出或乘积超合理上限（如 1e9 元素）抛 ValueError；shape 与存储一致性断言。守卫：越界维度负向 + 断言拒绝而非崩溃（在守卫内用小进程/超时保护）。
