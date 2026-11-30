# Issue #382: [eval·高] eval/exec 无法 import 源模块；导入模块内 eval 读写分裂

- **分类**: eval/import（作用域与解析）
- **风险**: 高（`eval("import mod")` 必然失败；导入模块内 eval 读本模块全局、写入口模块全局——静默写错命名空间）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P1 批次）

## 现象

1. eval 编译器 entryDir 取 "<eval>" 的 parent（空）→ 入口目录模块编译期找不到；经 cwd/AL_MODULE_PATH 找到时 canonical id 回退为 `mod_<fnv1a64(abs)>`，`InstImportModule` 运行期按该 id 探测 `mod_<hash>.al/.alc/lib*.so` 全部落空 → ImportError。连带 eval 内导入按 cwd 解析，违反 SPEC 的搜索顺序条款。
2. eval 无 dict 参数时：读取沿帧链解析到导入模块 A 的命名空间，写入经 `SyncNamesToGlobalVars` 固定写 `codes_[0]`（入口模块）——`amod.x` 读旧值、入口 `x` 被改。

## 影响

eval 内模块化代码不可用；eval 写目标与读来源不一致。

## 修复方向

eval 编译器继承宿主帧的 entryDir/canonical 基准（或运行期按宿主模块解析）；无 dict 写目标改为"读取命中的命名空间"（或 SPEC 明文定案为入口模块并实现读对称）。守卫：eval("import mod") 三布局（cwd/entry/AL_MODULE_PATH）；导入模块内 eval 读写对称探针。
