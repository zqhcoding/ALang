# Issue #306: [cache/中] 编译器布局演进不失效旧 .alc：10-14 缓存 × 11-19 编译器 = 运行时 TypeError（'co' requires a function, not a graph），缓存键缺编译器版本指纹

- **分类**: 字节码缓存（kCacheVersion 始终为 1 × 编译器演进），即跨版本缓存失配
- **风险**: **中**。升级二进制后仍命中旧缓存的用户，会碰到随机的运行时 TypeError
  或未定义行为。#278 验收注记已预告「正式版引入版本戳前，升级后清缓存是规程」，
  但这条规程只保护知道规矩的人。本轮 Linux 主机在实机上确认：同源文件
  「命中陈旧缓存 = 崩、无缓存 = 绿」。
- **日期**: 2026-11-20（审计轮 Linux 主机聚焦套件甄别）
- **状态**: resolved（2026-12-07 审计方验收通过，见 `reviews/issues/tofix_issue_306_resolved.md`）。原状态记录：tofix（2026-11-23 开发方修复已提交进树，待验收）。缓存头 Build ID
  的种子从「opcode 表哈希」扩为「opcode 表哈希 + 编译器语义版本常量
  （kCompilerSemanticsVersion，首版即翻为 2）」。只改发射行为、不动
  opcode 表的编译器变更（参数注解实约束/图参数/模块符号绑定/return
  拆分配对等），随提交翻常量即可让旧缓存全量失效重建。头部布局不变（同一 8 字节
  字段，值变化），10-14 旧缓存按失配拒命中。SPEC §21.7.3 Build ID 条目
  同步记录随版本翻新的纪律。守卫 tests/cache/test_alc_compiler_version_fingerprint.al
  三轮全过：旧指纹缓存拒绝命中、重编译后输出正确、缓存以当前指纹重写。
  cache+module 聚焦 44/44 全绿。

## 观测行为（实测，Linux 主机 deepin/gcc，HEAD `4f6573c71` + cli 修复补丁）

| 场景 | 结果 |
|---|---|
| `al tests/coroutine/test_co_preempt_signal_storm.al`（tests/coroutine/.alc 内有 **2026-10-14** 编译的陈旧缓存） | **rc=1** `TypeError: 'co' requires a function, not a graph` @ :57（5/5 确定性） |
| 同内容复制到无缓存目录（.patches/iso5，含全量 177 兄弟文件） | rc=0 PASS（4/4） |
| 删除 `tests/coroutine/.alc` 后原地重跑 | rc=0 PASS |
| `--bytecode-cache=disable`（开关参数置于脚本路径前重测） | rc=0 PASS（禁缓存读即干净，崩溃来源就是陈旧缓存本身） |

- 缓存 `IsValid` 只校验源文件身份（源自 10-14 未改 → 缓存"合法"命中），
  不感知编译器字节码布局演进（11-18/11-19 的参数注解实约束、图参数
  修复、模块符号绑定批次）；
- 运行时 `co` 路径 `codes_[codeIndex].type != CodeFunction`（spawn.cc:165/
  173）读到旧布局下的错位代码项；
- 审计方甄别过程中，`--bytecode-cache=disable` 对照第一次失效，原因是 #302 的
  参数错位缺陷：参数置于脚本路径后会被静默忽略。前后踩坑三次，
  实证了 #302 的影响范围。

## 影响

- 编译器/运行时演进的每次合入，都让所有旧 `.alc` 成为潜在地雷（用户侧、
  验证侧、下游分发侧皆是）；
- 套件断点续跑的陈旧判定（tests/.run_state/）叠加缓存陈旧会产出假绿/
  假红混合态（本轮 Linux 主机聚焦套件主轮/单 worker 轮对该测试的 PASS 即为
  前一会话 checkpoint 的陈旧判定，--fresh 后需重跑取真值）。

## 修复方向

1. 缓存键掺入编译器版本指纹。编译器语义变更批次要随手翻指纹：字节码
   布局或语义变更的提交，必须在同一提交里更新指纹，回归验证需补一条
   "旧指纹缓存拒绝重编译"的用例。kCacheVersion 按 Owner 规则保持 1 的前提下，
   指纹放载荷头独立字段；
2. 或最省事的方案：`IsValid` 增加"构建时间戳 > 缓存创建时间戳 ⇒ 重编译"的粗粒度
   失效（升级即全量重编，简单但启动变慢）；
3. SPEC §6.7/§12（缓存语义）与 #278 验收注记同步更新收尾。

## 复现命令

```bash
# 在有陈旧 .alc 的检出上（tests/coroutine/.alc 早于编译器演进批次）：
al tests/coroutine/test_co_preempt_signal_storm.al           # rc=1 TypeError
rm -rf tests/coroutine/.alc && al tests/coroutine/test_co_preempt_signal_storm.al   # rc=0
```

## 复现测试用例

`tests/cache/test_alc_compiler_version_fingerprint.al`（随修复一并提交入库：旧
指纹缓存必须拒绝命中并重编译）。

## SPEC 引用

SPEC §6.7（缓存）、§12（模块系统）、§24（环境变量/缓存开关）。

## 源码证据

`lang/c/compiler/bytecode_cache.cc`（IsValid 只校验源文件；kCacheVersion
始终为 1 的 Owner 规则）；`lang/c/vm/core/coro/spawn.cc:165/173`（运行时暴露点）。
