# tofix_issue_452 — 模块路径导入的字节码缓存依赖级联修复

- **状态**: tofix（2026-12-09，开发方修复落树，待审计方验收）
- **对应发现单**: `reviews/issues/issue_452_module_path_cache_cascade_20261209.md`

## 根因

依赖指纹机制不使用编译期解析结果，而是在保存/校验时用一个新的 `ModuleLoader`（仅锚定模块自身目录、无入口根导入路径、不解码 `__alc_parent_dir__` 标记）对依赖的规范标识按名重解析。规范标识是入口相对的，该重解析对模块路径解析形态的依赖必然落空 → 保存零哈希 → 校验跳过 → 子类缓存对基类变更永不失效。

第二个独立缺口（同族，发现单"范围注记"未覆盖）：指纹只含直接依赖，闭包链 ≥2 层时传递变更（B 改 → A 重编译但 A 源不变 → E 的指纹无感）不级联，陈旧烘焙布局在更深层复现同一症状。

## 修复设计（单一机制，非补丁堆叠）

**每个缓存的指纹 = 其传递依赖闭包的（规范标识，记录路径，内容哈希）列表**，一条校验规则：逐条按记录路径重建文件、哈希、比对，失配或缺失即失效。

- 闭包在编译期组装：每个模块在其缓存保存或缓存头加载完成时，向 `SharedModuleData::moduleClosureEntries` 发布自含闭包记录（自条目 + 自依赖闭包）；导入方合并直接依赖的记录，传递性由构造保证
- 记录路径 = 编译期导入解析实际选中的文件（入口相对优先，跨卷/逃逸时绝对路径），模块路径解析的依赖与同目录依赖同权重入闭包
- 原生模块与预编译 `.alc` 依赖按名在运行期解析，不入闭包（维持既有零哈希语义）
- 同 run 生效：闭包在导入方校验时直接包含最深依赖的哈希，链上任一变更立即使整链缓存失效并当次重编译，不存在"先崩溃后恢复"的窗口
- 版本号不动：`kCacheVersion` 恒为 1（Owner 规则），格式演进由编译器源指纹（`FP_DIRS` 覆盖 cache 源文件）使旧缓存整体重编译

## 变更面

- `lang/c/compiler/cache/bytecode_cache.{h,cc}`：头部依赖段改为闭包三元组（版本号不动）；`File size` 扩为 uint64；`Save` 组装闭包并以出参返回自含闭包记录；`IsValid` 单一闭包校验（含缺失即失效）；未解析的源形态依赖打 `LOG_W`（原缺陷静默潜行的诊断面）
- `lang/c/compiler/cache/module_path.{h,cc}`：新增 `RecordedDepPath`（指纹路径形态）；`ModuleCacheFilePath` 增 `createDirs` 参数（校验路径不产生目录副作用）
- `lang/c/compiler/compiler.h`：`SharedModuleData::moduleClosureEntries`（闭包记录表）+ getter
- `lang/c/compiler/module_import.cc`：模块完成时写闭包记录（fresh 保存出参；缓存加载采用头内条目——其哈希刚通过校验，采用即合理）
- `lang/cli/main.cc`、`lang/c/vm/core/import.cc`、`lang/c/vm/core/debug_trace.cc`、`lang/c/compiler/compiler.cc`：入口/运行时保存接线与校验入口目录传参

## 验证记录（macOS arm64，2026-12-09）

- `tests/cache/test_cache_consistency.sh`：**68/68 全绿**（修复前 51/68——20 个失败精确覆盖级联缺陷家族）。Test 13（发现单验收标准）转绿
- 新增守卫 T15-T23：模块路径传递级联（含子类烘焙入口 + `.alc` mtime 取证）、同目录传递级联对照、基类删槽（陈旧子类静默成功必须消失）、槽重排写路径、字面量默认值变更、入口不动而基类变更、规范标识钉住语义（AL_MODULE_PATH 切换后输出保持稳定）、原生依赖缓存稳定、多根入口逃逸标识级联。全部镜像至 `.ps1`
- 既有钉测行为记录：槽重排（T18）修复前即绿——运行时既有实例布局回退覆盖该形态，测试转正为回归钉
- `bash tests/run.sh --only cache,module,class --with-suites`：三轮 157/157 + SPEC 438/438 + UT 123/122 + mem_suite 全绿
- T21 断言方向修正：规范标识是入口相对的，`AL_MODULE_PATH` 切换不改变标识→文件映射（运行期亦同），故正确语义是"输出保持稳定"而非"失效重编译"，测试钉住该契约
