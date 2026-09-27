# Issue #81 — 字节码 dump 以旧 `<<20` 布局解码 Inst_TryEnter 操作数

- **分类**: 诊断输出（cosmetic，不影响缓存往返正确性）
- **风险**: 低
- **日期**: 2026-09-23
- **状态**: resolved（2026-09-27 蓝军验收通过，守卫转正；修复提交见 git log）

## 复现测试用例

- `tests/cache/test_tryenter_dump_decode.al` — **RED 守卫**：dump 应显示真实 `catchPc=6`，当前显示 `catchPc=24576`。

## 现象

`al -c 'try { 1/0 } catch e : ZeroDivisionError { println(1) }'` 的字节码 dump：

```
1       0       TryEnter        catchPc=24576 catchVar=71
```

真实 catch 落地 pc 为 6；24576 = 6 << 12（旧 20 位布局解码 32 位打包值的伪影）。catchVar 显示正确（71 恰好落在低 20 位内，掩盖了问题）。

## 源码证据

- 打包：`lang/c/compiler/compiler.cc`（CompileTry，`(catchPc << 32) | catchVarIndex`）。
- 解码：`lang/c/compiler/cache/bytecode_cache.cc:486` 注释与 `:792-796` 仍按 `(catchPc << 20) | varIndex` 旧布局渲染。

## 危害

- `--dump` 调试输出与真实字节码不符，误导手读字节码的调试/审计（缓存序列化本身按原值往返，无功能影响）。

## 修复建议

dump 解码改为 `(raw >> 32, raw & 0xFFFFFFFF)`（或与编译器共享打包/解包辅助函数，消除双份布局知识）。
