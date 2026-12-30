# Issue #531: [reload·中] 模块体重跑使 exit handler 逐代累积：每次 reload 多一次退出调用

- 类别：模块热重载
- 风险：中（fs.waitChange 驱动的反复 reload 下退出处理器线性累积；timer/信号登记同族）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-20 开发方修复完成，待审计方验收；修复记录见 reviews/issues/tofix_issue_531.md）

## 现象（实测，macOS arm64 release，自子进程）

模块体 `registerExitHandler(function() { print("EH") })`；用户脚本 import 后 `reload("lib")` 一次：

- 退出输出两行 `EH`（两代登记都触发）。
- 每次多一代 → N 次 reload 后 N+1 次。

reload 重跑模块体是 SPEC 记载的语义（§15.2：副作用再次执行），但旧代登记永不撤销未记载——重复登记的资源族（exit handler、事件环回调、信号处理器）都按每次 reload 递增。

## 复现测试用例

`tests/module/hotreload/test_hot_reload_exit_handler_dedup.al`（守卫已写入仓库，当前 RED：`reload accumulated exit handlers: 2 invocations`）。

## SPEC 引用

§15.2（模块热重载：副作用重跑语义；未写旧代登记存续——需按所选方案补段）。

## 源码证据

`lang/c/vm/core/import.cc:965-1024`（ReloadModule 重跑模块体）；快照仅覆盖命名空间 attrs（`:982-986`），原生侧登记表（exit handlers/事件环/信号）不在快照与撤销面内。

## 影响

重载驱动的工作流（编辑保存 → watch → reload）在退出时执行 N+1 个 handler；重复 fs.watch/定时器登记按代数增长。

## 修复方向

方案 A：模块体登记类副作用（registerExitHandler 等）按代登记、新代生效时撤销旧代（生命周期与代码代绑定）；方案 B：登记 API 幂等化（同闭包重复登记去重）。SPEC 补写所选语义。
