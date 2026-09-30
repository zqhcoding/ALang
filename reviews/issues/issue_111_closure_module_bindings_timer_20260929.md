# Issue: 定时器协程调用的闭包丢失模块符号绑定与捕获（CallMethod-on-void）

- **日期**: 2026-09-29
- **状态**: open
- **严重度**: 高
- **类别**: VM 闭包捕获 × 定时器/协程上下文 × 模块符号解析
- **发现途径**: 下游 TUI 应用（ATUI）启动期崩溃：flush 定时器回调
  `me.FlushTimerFired()` 报 `TypeError: expected object or string slot for
  CallMethod, got: void`（app.al:264/272 行号错位）；退出期同类崩溃
  `NameError: not defined symbol: 'ew'.`（符号名疑似截断/乱码）。

## 确定性触发证据（下游重建路径）

下游应用在第二个 App 生命周期（`Quit(42)` 重建后第二次 `App::Init`）内
确定性崩溃于 `keymap.Bind`（app.al:181，quitKeys 循环）：

```
NameError: not defined symbol: 'ew'.
```

即：先完整跑过一个 App 生命周期（含 50+ 闭包创建）后，第二次
`App::Init` 中的 quitFn 闭包即触发同名符号表污染。真终端操作数分钟后
退出时的崩溃同签名。

## 追加证据（2026-09-30，闭包密集程序的确定性污染）

同一应用更多场景（closure-heavy：BuildApp 一次创建 50+ 闭包后）：

- 退出路径：`q`/`Ctrl+D` → quitKeys 闭包 `app.Quit(0)` →
  `NameError: not defined symbol: 'ew'.`（符号名乱码、行号指向
  app.al:181）→ 故障退出码 1（应为干净退出 0）。
- 鼠标回调：`FileListWidget.OnEvent` 确认进入分支（日志
  `flw down row=1`），但其捕获的 model 别名调用无效果（CallMethod-on-void
  或静默无操作）——先创建的闭包捕获槽被后续闭包创建污染。
- 对照：创建闭包较少的最小装配（同构 4 个子组件）完全正常。

结论不变：闭包捕获槽位在创建者帧返回后被复用/污染（形状与数量敏感），
upvalue 语义未达成。

## 现象

- 方法内 `me = this` + `After(ms, 闭包)`：闭包由 TimerLoop 协程延迟调用时，
  捕获的 `me` 读为 void → `CallMethod, got: void`。
- 闭包体内引用**其他模块的导入符号**（如 `TruncateToWidth`）报
  `NameError: undefined module symbol 'TruncateToWidth'`，且错误行号错位
  （指向无关的字段声明行/注释行）。
- 符号名出现截断形态（`'ew'`），提示符号表/名字槽位被污染。
- **形状敏感**：精简后的独立复现（co + sleep + 单闭包 + 捕获别名/模块函数/
  容器取回调）全部通过；仅当同一作用域先创建大量闭包（如 43 个键位绑定）
  或模块闭包密度高时确定性崩溃——指向捕获槽位分配/复用缺陷。

## 已验证的边界

- `test_timer_closure_capture.al`（co+sleep+单闭包，捕获别名+公开字段+
  模块函数）→ 通过（对照）
- `test_container_closure_captures.al`（容器取回闭包调用，捕获）→ 通过（对照）
- `test_timer_heap_closure.al`（堆 + TimerLoop + 创建者返回后触发）→ **失败**
  （2/2 检查失败：创建者存活与返回两种情形均丢捕获）

## 复现

```bash
cd ~/repo/alang/tests/coroutine
~/repo/alang/output/bin/al test_timer_heap_closure.al   # 预期 PASS，实际 FAIL
```

下游完整现场：ATUI 仓库 reviews/issues 中 FreeAccess 启动/退出崩溃记录 +
`/tmp/freeaccess.log`（`app run fault` 于首帧渲染前）。

## 请求

闭包捕获环境需在创建者帧返回后保持稳定（upvalue 语义），协程/定时器上下文
中的模块符号绑定需与主协程一致；错误行号与符号名需如实报告。
