# Issue #229: [编译器/字节码缓存] 编译期诊断不随缓存命中重放 + Windows 缓存键 mtime 粒度缺口：spec 6.7 警告在缓存命中下静默消失

- **分类**: 编译器 × 字节码缓存（可观测语义分叉）/ 跨平台
- **风险**: 中（警告属诊断，不是执行语义，但 fresh/cached 两次运行的可观测行为不同；套件内的警告断言用例因此在 Windows 单 worker 轮始终为红）
- **日期**: 2026-10-29（审计方 Windows 主机矩阵 run 3 甄别，加 macOS 本地对照）
- **状态**: resolved（2026-10-30 审计方验收通过。修复 `66aee2a0` 处理了 warning_pins 用例的问题；状态行在 2026-11-16 审计中与实际对齐）
- **关联**: tests/functions/test_extern_warning_pins.al（受影响用例）；#215（测试可移植性家族，另一处 Windows 平台问题）；spec 6.7（警告语义出处）

## 观测行为（实测）

**问题 1（跨平台）：缓存命中时丢弃编译期诊断。** 同一文件首次编译会打印警告，
`.alc` 命中重载后完全静默：

```
# macOS 本地（HEAD 0ecbac7a）
output/bin/al /tmp/warnprobe/case1.al   # warning: extern 'fresh_name' resolves to no outer variable ...（警告在场）
output/bin/al /tmp/warnprobe/case1.al   # 零输出（缓存命中 case1.alc，警告消失）
```

**问题 2（Windows 特有）：快速重写同路径文件不会让缓存键失效。** 测试每轮用
`fs.writeFile` 重写同一路径的 case 文件，然后 spawn 子进程；NTFS/实现层的时间戳
粒度让紧邻的重写命中了旧缓存：

```
# Windows 主机（Windows host），同一 case 路径：
首跑            → warning 在场（444B stdout）
重写后 ~50ms 再跑 → 零输出（缓存命中，警告丢失）
--bytecode-cache=disable → warning 在场（444B）
```

macOS 上同样的操作（重写后重跑）警告仍然出现，键失效正常生效。两个平台的差异使
`test_extern_warning_pins.al` 的套件形态只在 Windows 单 worker 轮失败：主轮首跑
时键未建，警告在场，PASS；单 worker 轮命中主轮留下的缓存，警告缺失，FAIL。
缓存位置是 case 文件所在目录下的 `.alc/`（Windows 为
`%TEMP%\.alc\`，跨轮存活）。

## 套件证据（Windows 主机 run 3 矩阵 + 审计方甄别）

- run 3：`functions/test_extern_warning_pins.al` 主轮 + 单 worker 轮双 FAIL。
- 审计方定位出套件 cwd 缺口（run.ps1 的 `Invoke-Alang` 未设
  `WorkingDirectory`，子进程的相对路径全部失效，该问题已另行修复）。消除后重跑：
  主轮 PASS，单 worker 轮仍 FAIL，断言 `case1: warning missing, got: `。
- 上表探针把失败定位到缓存键和重放语义上：与同进程 env（AL_CO_MAXPROCS）无关，
  警告是否在场完全由缓存状态决定。

## 修复方向

1. **重放语义**：`.alc` 携带编译期诊断记录（警告 span + 文本），缓存加载时
   原样重发，使 fresh 与 cached 编译的可观测输出一致。或
2. **键语义**：缓存键改为内容哈希（重写必然失效），并把"诊断是否已告知"与缓存
   解耦。最小自保措施：受影响用例比照其姊妹用例
   `test_extern_shadow_bytecode.al` 的自测形态，加上
   `--bytecode-cache=disable` 关闭缓存（属测试维护，不掩盖 1/2 的语义分叉）。

## 复现命令

```
# 任意平台；case 文件放临时目录：
printf 'function Make() {\n    extern fresh_name\n    fresh_name = 7\n    return fresh_name\n}\nassert(Make() == 7)\n' > <tmp>/case1.al
output/bin/al <tmp>/case1.al    # 警告在场
output/bin/al <tmp>/case1.al    # 零输出（缓存命中）——分叉点
# Windows 附加面：重写同文件后立刻重跑 → 仍零输出（键未失效）
```
