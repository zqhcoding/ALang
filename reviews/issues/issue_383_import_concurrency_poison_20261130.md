# Issue #383: [import·高] 导入并发竞态；失败毒化误报循环导入；仅 .alc 成环无限重执行；大小写双实例；目录劫持；失败 init 泄漏锚

- **分类**: 模块导入（并发与失败路径）
- **风险**: 高（并行模式双 worker 首导入竞态可崩；编译失败毒化进程级状态；仅字节码模块成环无限重放副作用）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P1 批次）

## 家族清单

1. 导入注册表/`moduleSourcePathToIndex_`/`codes_` 变更无锁，InstImportModule 在任意 worker 执行：双协程首导入同一模块双双 miss → 双编译 + `codes_` push_back 与他线程 `codes_[frame->code]` 读竞态（vector 重分配 UAF 面），且产出双实例互相覆盖。
2. 源码编译失败的模块残留进程级 `compilingModules_`（erase 只在成功路径）：`try { eval("import bad") } catch {}` 后再次导入报"circular import detected"而非真实语法错误。
3. 仅 `.alc` 形态的导入绕过编译期成环守卫：A.alc ↔ B 环在运行期互相重跑模块体直到递归上限（副作用重复执行）。
4. 大小写不敏感 FS（APFS）：dedup 键保留大小写 → 同一物理文件两个实例、命名空间分叉。
5. 目录名 `<mod>.al` 通过 exists 探测劫持解析，lexer 报"fail to read line."误导。
6. 模块体抛异常：锚定命名空间 GcRef 无释放路径，重试一次泄漏一个命名空间且模块体重放副作用。

## 修复方向

导入/注册表/eval 追加统一锁；compilingModules_ RAII 化；.alc 运行期导入加成环标记（注册即占位）；dedup 键折叠大小写；探测加 is_regular_file；失败路径释放锚或标记失败不可重试。守卫：并行首导入（AL_CO_MN=2）、失败重试、.alc 环、大小写双拼、目录劫持、失败后重试泄漏量。
