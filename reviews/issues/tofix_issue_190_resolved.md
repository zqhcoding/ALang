# tofix_issue_190: boot 期 Intern use-after-poison 修复验收档案

- **对应 issue**: `issue_190_boot_module_import_intern_use_after_poison_20261016.md`
- **状态**: resolved（2026-11-11 审计方本机 ASan 全矩阵验收通过）
- **修复提交**: `aa1687f0`（AllocPage 整页 unpoison + carve 首槽显式 unpoison + SealSharedSlot/金丝雀读者补 MemDebugOn 门控对称化）
- **日期**: 2026-10-16 修复合入 / 2026-11-11 审计方验收

## 根因（双面）

1. **门控不对称（主因）**：`SealSharedSlot`（carve 封毒 + 金丝雀）在 ASan 构建下
   无条件生效，而 pop 路径的 unpoison 与 Free 路径的封毒被 `MemDebugOn` 门控。
   `AL_MEM_DEBUG=0` 时，carve 页槽位被封毒，且交付前无人解除，因此每个新
   carve 页的首批分配必然触发 use-after-poison（import 程序的 Intern 风暴触发
   carve，导致确定性的 boot 崩溃，exit 134）；
2. **mmap 陈旧 shadow 继承 + carve 首槽直返无 unpoison**：`::mmap` 绕过 ASan
   拦截器，新映射继承先前映射留下的 f7/fd 残毒。是否命中取决于 VA
   （虚拟地址）复用的运气，这解释了交互会话中 1-in-N 的复现概率。

## 修复内容

- `AllocPage` mmap 后整页解除陈旧 shadow；
- Refill carve 分支首槽交付前显式 unpoison；
- `SealSharedSlot` 的封毒与金丝雀读者补上 `MemDebugOn` 门控，与 Free 封毒、
  pop 解除使用同一门控（`AL_MEM_DEBUG=0` 时毒 shadow 全链路不建立）。

## 审计方验收（2026-11-11，本机 macOS arm64 ASan 构建）

按单内复现表逐项复跑；修复前这些形态确定性地以 134 崩溃：

| 形态 | 结果 |
|---|---|
| `AL_MEM_DEBUG=0` + `import fs`/`import os` boot ×8 | 8/8 exit 0 |
| `AL_MEM_DEBUG=1` + 同 boot ×2 | 2/2 exit 0 |
| `tests/cache/test_string_const_cache_uaf.al --double`（AL_MEM_DEBUG=0） | PASS（all asserts passed） |
| ASan 构建 module 类目（每测试含 import → Intern → carve 路径） | 36/36 ×3 轮全绿 |

代码审阅：门控对称化后，`AL_MEM_DEBUG=0` 时全链路（封毒/解除/金丝雀）一致关闭，
`=1` 会话保留双簿排查能力；修复方向与 §21.7「毒 shadow 建立与解除必须成对
且同门控」契约一致。

平台注记：FA 交互启动 ×6 与浸泡 ×2 为开发方 2026-10-16 记录，本次验收未重跑
（下游会话资产），不影响本机全矩阵结论。
