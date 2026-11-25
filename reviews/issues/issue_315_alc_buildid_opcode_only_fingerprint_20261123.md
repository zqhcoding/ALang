# Issue #315 — [缓存指纹/中] CompilerBuildId 只哈希 opcode 表：不改 opcode 的编译器行为变更留下静默陈旧缓存

- **分类**: 编译器缓存（.alc 有效性指纹覆盖面）
- **风险**: **中**（编译器行为变更后，下游既有 `.alc` 不失效——按旧字节码派生
  的构造表/校验表继续生效；行为缺陷可被陈旧缓存长期掩蔽，重建即浮出，形成
  "代码没坏、缓存一刷就红"的误判面）
- **日期**: 2026-11-23；2026-11-25 收口
- **状态**: resolved（2026-11-25，取方向 B）

## 事实（#314 归属定锤实证）

`CompilerBuildId` 的载荷是 opcode 表（声明序名称）。编译器**不改 opcode 集**
的行为变更（如 11-18/11-19 的诊断/注解/符号绑定系列）不改变指纹 → 下游既有
`.alc` 继续按旧编译器产出的字节码生效。#314 的类符号池泄漏（预存缺陷）在被
掩蔽状态下，随某次 opcode 表变更（4bbccf123 新增指令）强制重建才浮出，下游
据此误判为该提交引入的回归。

## 实施内容（方向 B：编译器源集内容哈希）

1. **构建期指纹**：`lang/cmake/compiler_fingerprint.cmake` 以自定义目标在
   **每次构建时**重算 `lang/{c/compiler,c/lexer,c/parser,c/ir,c/common,common}`
   的内容 SHA1，写入 `build/lang/generated/compiler_fingerprint.h`（仅哈希
   变化时改写，避免无谓重编）。自定义目标而非 configure 期计算是关键——
   `bash build.sh -i` 从不重跑 cmake，CONFIGURE_DEPENDS 只在文件清单变化时
   重新 glob，configure 期哈希会在增量构建中冻结，恰好错过它要覆盖的
   内容编辑场景（实施过程实测确认）。
2. **种子折入**：`BuildOpcodeTableSeed()` 在 opcode 表之外折入
   `srcfp:<hash>` 项；`vm/runtime/jit/cli` 面只执行不产出字节码，不入集。
   UT 语言归档以自有 include 集编译缓存 TU（无生成头），经
   `__has_include` 守卫跳过该项——两个进程各自算 build id，无需一致。
3. **失效语义不变**：哈希不匹配 → 缓存重编（现状保证的退化路径），无新增
   崩溃面。

## 端到端验证

```bash
bash build.sh -i && cat build/lang/generated/compiler_fingerprint.h
printf '\n// probe\n' >> lang/c/lexer/lexer.cc && bash build.sh -i
# → 头文件哈希变化 + bytecode_cache.cc 重编（构建日志可见）
git checkout lang/c/lexer/lexer.cc && bash build.sh -i
# → 哈希回落，陈旧 .alc 拒用重写（.alc mtime 前后对比）
bash tests/run.sh --only cache   # 6/6 ×3 轮
```

## 关联

- `issue_314_class_body_member_access_attr_leak_20261123.md`（掩蔽/浮出的
  实证案例）
