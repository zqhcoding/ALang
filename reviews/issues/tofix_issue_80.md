# tofix Issue #80: .alc 载荷无完整性校验（截断 SIGABRT / 位翻转执行垃圾字节码）

- **修复**: 2026-09-24
- **对应 issue**: `issue_80_alc_payload_integrity_sigabrt_20260923.md`
- **状态**: tofix（待蓝军验收）

## 根因与修复

`IsValid` 只校验源文件（mtime/size/hash），载荷零校验；`Load` 全程
「LOG_E 继续」式读取（ReadVarint 失败返回 0、ReadU32/ReadString 不查
读取结果），截断缓存带伤成功后 `VM::Run` 抛 "no executable code" 逃逸
到 terminate；位翻转载荷直接反序列化执行。ReadString/各 count 无上限
构成无界分配面；stringPool ref 无边界检查构成越界读面。

修复（`lang/c/compiler/cache/bytecode_cache.h/.cc`）：

1. **载荷校验和**：Save/SaveStandalone 先将载荷（依赖表+字符串池+代码
   段）序列化进内存，FNV-1a 64 校验和写入头部（contentHash 之后）；
   Load 先缓冲整个载荷、校验通过才反序列化。
2. **fail-fast 反序列化**：ReadU32/ReadU64/ReadS64/ReadString/ReadVarint
   任何读取失败抛 `CacheCorruptionError`；Load 顶层 try/catch 兜底 →
   返回 false → 调用方回退重编译。`IsValid` 同样以 try/catch 包裹。
3. **上限约束**：depCount/poolSize/codeCount 及 DeserializeCode 全部
   内部计数 ≤ 剩余字节数；ReadString 长度 ≤ 剩余字节数；全部
   stringPool ref 边界检查（含两个 hash-map 反序列化器）——消除无界
   分配与越界读。
4. **SPEC §20.3**：补载荷完整性校验契约与 `-f/--from-cache` standalone
   语义（跳过源三检、保留 magic/版本/载荷校验），兑现 issue 修复建议 4
   与 stage7a 观察项 ②。
5. **kCacheVersion 保持 1**（所有者既定规则，`9bbb35ae`「发布前保持 1，
   发布前删除 .alc 再执行」）：格式有变但无兼容包袱，陈旧缓存靠校验和
   /严格读取自然失配重编。头文件注释已把该规则文档化。

注：格式新增 8 字节校验和字段；所有者规则下版本号不动，旧 .alc（无校
验和字段）会以 fail-fast 读取失败 → 重编译，无正确性风险。

## 验证记录（红方）

- 守卫 `tests/cache/test_alc_corruption_robustness.al` 转正：截断至半、
  中段交换、池尾交换三形态均「校验失败日志 + 干净重编译 + 正确输出」
  （修复前：截断 SIGABRT RC=134）；零长度/垃圾头部既有良性形态保持。
- tests/cache 全套 + 双轮缓存往返（写入/加载）验证排期在全量回归。

## 关联修复（同提交依赖）

守卫的 `SwapBytes` 依赖 `bytes + bytes` 拼接（data 切片重组）。SPEC
§9.8 开篇即「与 Python 3 的 bytes 语义一致」（Python bytes 支持 `+`），
实现缺失，随本单补齐 `InstBinaryAdd`/`InstBinaryAddConst` bytes 分支并
在 §9.8.2 操作表补 `b1 + b2` 行（独立提交）。
