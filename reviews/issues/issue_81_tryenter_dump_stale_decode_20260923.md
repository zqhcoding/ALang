# Issue #81: 字节码 dump 以旧 `<<20` 布局解码 Inst_TryEnter 操作数

- **分类**: 诊断输出（cosmetic，不影响缓存往返正确性）
- **风险**: 低
- **日期**: 2026-09-23
- **状态**: resolved（2026-09-27 审计方验收通过，守卫转正；修复提交见 git log）

## 复现测试用例

- `tests/cache/test_tryenter_dump_decode.al` 是 RED 守卫：dump 应显示真实的 `catchPc=6`，当前显示 `catchPc=24576`。

## 现象

`al -c 'try { 1/0 } catch e : ZeroDivisionError { println(1) }'` 的字节码 dump：

```
1       0       TryEnter        catchPc=24576 catchVar=71
```

catch 块的真实 pc 为 6；24576 = 6 << 12，是用旧 20 位布局解码 32 位打包值得到的假值。catchVar 显示正确（71 恰好落在低 20 位内，掩盖了问题）。

## 源码证据

- 打包：`lang/c/compiler/compiler.cc`（CompileTry，`(catchPc << 32) | catchVarIndex`）。
- 解码：`lang/c/compiler/cache/bytecode_cache.cc:486` 的注释与 `:792-796` 仍按 `(catchPc << 20) | varIndex` 这个旧布局渲染。

## 危害

- `--dump` 的调试输出与真实字节码不一致，会误导人工阅读字节码的调试和审计。缓存序列化本身按原值往返，没有功能影响。

## 修复建议

dump 的解码改为 `(raw >> 32, raw & 0xFFFFFFFF)`，或者与编译器共用打包和解包的辅助函数，避免同一份布局知识在两处各写一遍。
