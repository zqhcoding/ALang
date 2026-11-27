# Issue #80: .alc 载荷无完整性校验：损坏缓存 SIGABRT 或垃圾字节码被执行

- **分类**: 字节码缓存健壮性
- **风险**: 中（可用性 + 诊断可信度；头部 magic 完好时全部触发）
- **日期**: 2026-09-23
- **状态**: resolved（2026-09-27 审计方验收通过，守卫转正。修复提交见 git log）

## 复现测试用例

- `tests/cache/test_alc_corruption_robustness.al` — **RED 守卫**（场景 2「截断缓存」失败：子进程 SIGABRT，stdout 为空）。

## 现象（macOS arm64 release 实测矩阵，源文件保持不变）

| 损坏形态 | 结果 |
|---|---|
| 截断至一半（头部完好） | **SIGABRT (RC=134)**：ReadVarint 仅 LOG_E 不抛 → Load 在数据残缺的情况下仍报成功 → codes() 空 → `VM::Run` throw "no executable code" → 逃逸到 main 未捕获 → `std::terminate`（backtrace：`VM::Run → __cxa_get_globals → terminate`）|
| 载荷位翻转（^=0xFF，中段） | 同 SIGABRT，或 `TypeError: unexpected constant type` 归咎用户源码 1:1（垃圾常量被执行）|
| 载荷字节置零/交换 | 多数侥幸良性（RC=0 正确输出）。结果与损坏形态相关，不是确定性的防护 |
| 零字节文件 / 垃圾头部 | 优雅回退重编译（magic 校验拦住）|

关键：`IsValid` 只校验源文件（mtime/size/hash，`bytecode_cache.cc:73-142`），对缓存载荷自身零校验。头部 magic/version 完好即放行。

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §20.3（行 13727-13734）：「如果任何检查失败，则使缓存失效并重新编译」。载荷损坏属于检查失败，应重编译而非 abort/误执行。

## 源码证据

- `lang/c/compiler/cache/bytecode_cache.cc:1022-1028` `ReadString` varint 长度无上限（存在无界分配风险）。`:1052/1062` `ReadVarint` 失败仅 LOG_E。`:230-247` 各 count 在 `resize` 前无 sanity cap。`:1004-1014` `ReadU32/ReadU64` 不查 `in.read()` 成败。
- `lang/c/vm/vm.cc:6456` `VM::Run` 的 `no executable code` RuntimeError 逃逸 main。
- standalone `-f` 模式跳过源校验（`bytecode_cache.cc:112-115`）时同样无载荷校验，陈旧/损坏字节码直接执行。

## 危害

- 磁盘损坏/意外截断的 .alc 使解释器 abort（诊断信息指向 VM 内部而非缓存损坏）。
- 部分形态垃圾指令被执行，报错误导归因。
- varint/count 无上限，恶意或损坏文件可触发无界分配，构成 DoS（拒绝服务）风险。

## 修复建议

1. 头部追加载荷 checksum（如 16B hash 的 FNV 或 CRC64），Load 后校验，失败视为缓存无效 → 重编译。
2. Load 全程异常安全：任何反序列化失败（含 ReadVarint/EOF）→ 抛出并被调用方捕获 → 删除 .alc → 重编译，绝不以残缺数据报成功。
3. `ReadString`/count 加 sanity cap（如 ≤ 文件剩余长度、池 ≤ 合理上限）。
4. SPEC §20 增补：载荷完整性校验 + `-f` standalone 模式语义（当前未记载）。
