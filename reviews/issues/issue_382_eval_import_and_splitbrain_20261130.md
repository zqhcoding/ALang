# Issue #382: [eval·高] eval/exec 无法 import 源模块；导入模块内 eval 读写分裂

- **分类**: eval/import（作用域与解析）
- **风险**: 高（`eval("import mod")` 必然失败；导入模块内 eval 读本模块全局、写入口模块全局——静默写错命名空间）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-02，提交 `855c4952`）

## 现象

1. eval 编译器 entryDir 取 "<eval>" 的 parent（空）→ 入口目录模块编译期找不到；经 cwd/AL_MODULE_PATH 找到时 canonical id 回退为 `mod_<fnv1a64(abs)>`，`InstImportModule` 运行期按该 id 探测 `mod_<hash>.al/.alc/lib*.so` 全部落空 → ImportError。连带 eval 内导入按 cwd 解析，违反 SPEC 的搜索顺序条款。
2. eval 无 dict 参数时：读取沿帧链解析到导入模块 A 的命名空间，写入经 `SyncNamesToGlobalVars` 固定写 `codes_[0]`（入口模块）——`amod.x` 读旧值、入口 `x` 被改。

## 影响

eval 内模块化代码不可用；eval 写目标与读来源不一致。

## 修复方向

eval 编译器继承宿主帧的 entryDir/canonical 基准（或运行期按宿主模块解析）；无 dict 写目标改为"读取命中的命名空间"（或 SPEC 明文定案为入口模块并实现读对称）。守卫：eval("import mod") 三布局（cwd/entry/AL_MODULE_PATH）；导入模块内 eval 读写对称探针。

## 修复记录（2026-12-02）

1. **eval 导入锚点（项 1）**：eval.cc 的 eval Compiler 补 `SetEntryDirectory(nativeModuleLoader_.GetEntryDirectory())` + `AddModuleImportPath`（对齐 import.cc 运行期惰性编译模块的锚定方式）——canonical id 与主编译一致，运行期探测命中。
2. **导入绑定丢失**：eval 内 import 绑定编译为 StoreLocal（编译器把模块名预注册为 eval 帧局部），不进 names dict → 帧销毁绑定丢失。SyncNamesToGlobalVars 现同时收集 eval 帧**符号绑定的 vars**（非 Invalid/Void/End）一并同步。
3. **读写分裂（项 2）**：同步目标由固定 codes_[0] 改为 **eval 调用点帧**（site frame）：已知名写 site vars + site 命名空间 attrs（SyncModuleAttr 自守卫在当前帧——eval 帧无 module context 会静默丢弃，故直接 attrs.Insert）；未知名扩 codes_[0] 符号表（下一轮 eval 编译池种子）+ GlobalVars，site 有 module context 时再扩该模块符号表 + attrs。名字未知时顶层 eval 行为与旧契约兼容（x=9 落 entry globals）。
4. **eval 派发循环模块帧退出**：eval 循环的帧耗尽路径补 slice.cc 同款 returnModuleToCaller 处理（命名空间推调用栈、moduleCache_ 缓存、模块全局回填 attrs、CloseUpvalues）——旧路径把命名空间当结果槽吞掉，import 后的绑定 store 落空栈（"stack is empty. fail to store local"）。

守卫：`tests/module/test_eval_import_and_scope.al(+eval_fixture_mod.al)`——eval 导入（入口目录布局）+ 跨 eval 绑定持久 + 模块内 eval 读写对称（probe=9/amod-q=9）+ 顶层 eval 写 entry globals；AL_MODULE_PATH 布局以探针验证（记录于票据）。A/B：旧码导入 ImportError、probe=5/amod-q=5。焦点回归 module/builtin/basic/functions/cache/coroutine 全绿。
