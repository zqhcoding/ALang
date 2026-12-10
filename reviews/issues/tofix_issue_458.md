# tofix_issue_458 — 模块热重载落地

- **状态**: tofix（2026-12-10，开发方实现落树，待审计方验收）
- **对应需求单**: `reviews/issues/issue_458_module_hot_reload_20261210.md`

## 设计定案（票面方案三：语言级 reload 入口；--watch 工具链后续）

机制：`reload(name)` 内建（能力门控挂 Eval 门，与 eval/exec 同门）。架构事实：
`codes_` 是 StableVector 且只增不减——append-only 天然给出 Flutter 语义（在途帧与旧闭包
继续跑旧代码，新调用走新代码，零 JIT 失效风暴）。

reload 流程（票面验收逐条对应）：

1. 入口校验：模块已加载、非入口模块（base 0 拒绝并引导重启）、有记录的源路径（原生模块
   与预编译 .alc 拒绝）。
2. 源码解析（与导入同形状的 FindModuleFile）→  scratch 编译（失败抛可捕获
   RuntimeError，零状态触碰 = 原子性）。
3. **结构门**：新旧类逐类 diff——attr 名集合 + 类符号池内的属性顺序、方法集、weak 集、
   继承链。任何变化 → 引导错误 "changed structurally...requires a restart"，不安装。
4. append 安装（LoadModuleCodes：methodTable/parentClassCodeIndex/指令操作数重映射 +
   moduleRegistry_ 重指）。
5. **状态保留**：命名空间槽先拷出（LoadModuleCodes 可能重哈希 moduleCache_，旧迭代器
   失效——本实现的 use-after-free 已修复）；frame 打 `reloadPreserveState` 标志，
   SyncModuleAttr 变 fill-if-absent（既有状态保留）；体跑完后 FinishReloadBody 把
   新体的 function/class/graph 槽位覆盖回命名空间 attrs（新代码生效），其余保持快照值。
6. 失败回滚：体异常经 PopFrame(unwinding) 的 reload 分支 → RollbackReloadBody 恢复
   命名空间快照、registry/路径/缓存重指回旧版、标记 failed；追加的新码成为孤儿（无害），
   旧版本继续权威服务。
7. JIT：append-only 构造安全，无需驱逐；观察器无关。

## 已知边界（SPEC 注明）

- 级联重载导入方：v1 覆盖单模块（导入方通过命名空间动态解析在下次调用时可见新代码；
  跨模块类继承的派生类由 DefineClass 时的 LinkClassMethods 处理）。完整拓扑级联为后续。
- 参数化导入实例（`import m(args)` 的多实例）与原生模块不可 reload。
- 模块级 for-in 元素是模块全局（实时视图），reload 后闭包看到新值。

## 变更面

`coro_types.h`（reloadPreserveState 帧标志）、`vm.cc`（SyncModuleAttr fill-if-absent）、
`import.cc`（ReloadModule/CompileModuleSource/CheckModuleStructureCompatible/
FinishReloadBody/RollbackReloadBody）、`coro_types.h` + `vm.h`（Finish/Rollback 声明）、
`slice.cc`（module retire 处 FinishReloadBody 挂钩）、`vm.h` PopFrame unwinding 分支
（RollbackReloadBody 挂钩）、`intrinsic.h`/`compiler.cc`/`intrinsics.cc`（reload 内建 +
CapabilityKind::Eval 注释扩展）、`vm.h`（reloadSnapshots_/reloadOldBaseByNs_）。

## 验证记录（macOS arm64，2026-12-10）

- 手工场景（/tmp 沙箱）：源内自改源 + reload → 新函数生效（Compute x*2 → x*5）；模块级
  状态 version 保留（外部赋值 99 / 77 存活跨 reload）；结构性变化（类 attr 改名）拒绝并
  引导重启；体 throw → 可捕获、旧版本继续服务（原子性）；入口模块/未知模块拒绝。
- `--jit=disable` 同结果。
