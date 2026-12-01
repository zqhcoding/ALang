# Issue #419: [vm·低] 未观察故障的即时打印对无位置故障输出 "文件:0:0"，与 ReportError 的 line≤0 约定不一致

- **分类**: VM 诊断输出（MarkUnobservedFault 即时打印的格式一致性；非内存安全、非行为缺陷）
- **风险**: 低（仅 stderr 外观噪声与格式不一致；进程退出码与功能行为不变。多次退出场景下反复出现，下游用户可见）
- **日期**: 2026-12-01
- **状态**: resolved（2026-12-01，`MarkUnobservedFault` 即时打印复用 ReportError 的 line≤0 约定；守卫 `tests/ut/unobserved_fault_format/`）

## 修复与取证

- `VM::MarkUnobservedFault` 的 fprintf 增加 line≤0 分支：无位置故障打印 `文件: 类: 消息`（空文件名仍回退入口脚本、空类名仍回退 RuntimeError），有位置故障保持 `文件:行:列: 类: 消息`。`FormatUnobservedFaults`（退出报告的缩进汇总格式）维持原样，本票不涉。
- 守卫为 C++ UT（该打印只存在于内部完成路径，.al 不可直接驱动）：`tests/ut/unobserved_fault_format/test_unobserved_fault_format.cc`——无位置故障输出不含 `:0:0`、有位置故障保持行列、空类/文件回退在无位置形态内成立；stderr 经 dup2 捕获断言全串。
- 验证：`bash tests/run.sh` 全套（UT 段）PASS。

## 现象（实测，下游 Tide/AUI 移交）

环境：macOS arm64，release 部署版解释器，下游 Tide GUI 应用（入口脚本 `main.al`），点击窗口关闭触发 App 拆卸。旧实现拆卸顺序为先对三个服务协程逐个 `cancel()`、再在第二个循环里 `wait(2000)`。12 次关窗采样中 2 次在 stderr 出现：

```
main.al:0:0: CancelledError: coroutine cancelled
```

（`main.al` 为命令行入口脚本名，实际打印含其绝对路径。）两次命中均与下游全量套件通过、退出码 0 并存——该行是纯噪声，不改变进程结果。

## 根链（源码定位）

1. 取消落在服务协程正在执行的切片上：逐指令注入点已越过最后一次检查，切片随后到达 DONE，无分发点可注入。`slice.cc:1743-1754` 的诚实取消交付（honest-cancel DONE conversion）将取消记录为 fault：`faultMessage = "coroutine cancelled"`、`faultClassName = "CancelledError"`，而 `faultLineno`/`faultColStart` 保持默认 0（`vm/coro_types.h` 默认值），`faultFilename` 为空。该路径本身是契约的一部分（`cancel()` 返回 true 必须可观察到取消），本票不断言其语义。
2. 完成瞬间观察者尚未注册（cancel 循环未跑完、wait 循环未开始）：`FinishCoro`（`core/mn/scheduler.cc:1013-1017`）按 `faulted && resultWaiters.empty()` 记为未观察故障。
3. `MarkUnobservedFault`（`scheduler.cc:883-889`）的即时打印直接取 `faultLineno`/`faultColStart`（默认 0）并把空文件名回退到入口脚本，产出 `main.al:0:0: ...`。随后 wait 注册观察者并消费故障，进程仍 exit 0。
4. 对比：`lang/common/common.h:174-190` 的 `ReportError` 对 `line <= 0` 有明确约定——只打 `文件: 消息`、省略行列（common.h:187）。同一条"无位置故障"经两条报告路径得到两种格式，`0:0` 即来自即时打印未遵循该约定。

## 期望

无位置的故障在即时打印中采用与 `ReportError` 一致的 line≤0 形式（如 `main.al: CancelledError: coroutine cancelled`），或以显式占位（如 `<no position>`）替代 `0:0`，使行列缺位在输出上可辨识而不是伪装成坐标。即时打印策略本身（故障标记时先打一行、无论后续是否被观察）是 `scheduler.cc` 注释明示的设计，本票不请求改变策略，只请求格式一致。

## 影响与根因方向

- 影响：任何"先 cancel 后注册观察者"的下游拆卸形态都会以概率性窗口触发该输出；Tide GUI 采样 12 次命中 2 次。退出码不受影响。
- 下游状态：AUI 已在本次修复中把拆卸顺序改为"观察者先注册、后取消"（waiter 协程先 park 于各句柄再 cancel），该窗口在下游关闭；但 0:0 格式问题独立于该顺序存在，任何未来的无位置故障（同路径或其他写入 `faultLineno=0` 的路径）仍会以 `0:0` 形式出现。
- 根因方向：`MarkUnobservedFault` 的 fprintf 处复用 `ReportError` 的 line≤0 分支（或对空位置做同形省略）即可闭合；改动面为单处打印格式。

## 复现

概率性（竞态窗口），环境依赖，命令中性化：

```
cd <tide-checkout>
AL_MODULE_PATH=<aui-native-lib> <AL_BIN> main.al --gui
# 手动点击窗口关闭；重复多次（下游旧拆卸顺序下 12 次约命中 2 次）
```

判据：stderr 出现 `main.al:0:0: CancelledError: coroutine cancelled` 且进程退出码为 0。同族既有记录：issue_141 曾记录同路径现象（拆卸取消输入协程时取消异常逸出、进程仍 exit 0、属外观噪声），本票聚焦其 0:0 打印格式这一独立面。
