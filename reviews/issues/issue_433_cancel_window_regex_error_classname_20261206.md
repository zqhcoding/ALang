# Issue #433: [vm/coro·高] cancel 窗口竞态测试族确定性失败：t.wait 抛出 className 为 RegexError 的异常，预期 CancelledError

- **分类**: VM 运行时（协程取消 × 停车窗口注入 × 异常对象身份）
- **风险**: 高（取消路径的异常注入面出现错误类型的异常对象；四张取消窗口守卫全数失败，取消语义的守卫网当前是红的）
- **日期**: 2026-12-06
- **状态**: resolved（2026-12-07，守卫侧根因，运行时无缺陷，见文末修复记录）

## 现象（实测，macOS arm64）

四张取消窗口守卫在 2026-12-06 的 HEAD 全部确定性失败（每张直接运行 3/3 失败）：

- `tests/coroutine/test_co_cancel_sleep_window_race.al`
- `tests/coroutine/test_co_cancel_send_window_race.al`
- `tests/coroutine/test_co_cancel_select_window_race.al`
- `tests/coroutine/test_co_cancel_park_window_race.al`

统一形态：目标协程 cancel 后，`t.wait(2000)` 抛出的异常被脚本捕获时 `type(e).name` 是 **"RegexError"**，守卫断言
"cancel-in-window must interrupt the sleep, got RegexError" 失败。预期是注入点投递的 `CancelledError`。
没有取消路径会抛 RegexError，而测试代码完全不经 regex 模块——要么是 CancelledError 的 className 在异常对象
构造/注入点被写成错误名字（字符串槽错位），要么是 wait 的重投递路径拿了别的异常对象。

## 与当前工作树无关的定界

- 失败在本会话（12-06）的 P5 修复之前即存在：以 `7ab86298f`（P5 #417/#416 落库前）独立构建的 worktree 复跑，
  两张同样确定性失败并报同一 RegexError。
- 本会话 P5 #415 的改动（内置函数/迭代器/eval 缓存/浮点渲染）不触碰取消注入路径；聚焦回归中该族失败与
  #415 改动无交集。

## 复现命令（中立化）

```bash
cd <checkout>
bash build.sh
timeout 60 output/bin/al tests/coroutine/test_co_cancel_sleep_window_race.al
# 确定性 exit 1：AssertionError "cancel-in-window must interrupt the sleep, got RegexError"
```

## 排查方向

1. cancel 注入点构造异常对象的 className 来源（对 Recently created exception class-name interning 的偏移
   或错位；regex 模块的错误类共享同一字符串池区段）。
2. `t.wait` 对已取消目标的异常对象复用路径：wait 重投递时是否复用了错误的 Exception 对象（池上另一类型）。
3. 对照 43cc43c04（cancel 跨停车窗口投递修复）之后引入或暴露的注入路径——该提交改动了
   CoroBlock/MnParkForResult 的 cancel 重查逻辑。

## 修复记录（2026-12-07）

根因在守卫，不在取消路径。票据假设的两种形态（className 字符串错位、wait 重投递拿错对象）均不成立：
运行输出第一行就是答案——`RegexError: unhandled exception in coroutine: re.match: match limit exceeded`，
被捕获的是一个**真实**的 RegexError，不是被错标的 CancelledError。

四张测试以灾难性回溯正则 `re.match("(a+)+$", "a".repeat(26) + "!")` 作「~100ms 原生 CPU 燃烧器」（目的：
让目标协程的 slice 停在原生调用内不可抢占）。该燃烧器依赖 #405 修复（`2659df6d`）之前的旧语义——匹配上限
超出静默当作「无匹配」。#405 按 SPEC 对齐后「上限/UTF 错误一律抛 RegexError」（与 sub 的既有行为一致），
燃烧器在达到上限时（约数毫秒，远早于预期的 100ms）抛出 RegexError，目标协程以该 fault 收场，`t.wait`
重投递的正是这个真实 fault。票据「失败早于 P5 #415」的定界与此吻合：#405 落库（12-04）同样早于该定界点。

修复（守卫侧）：四张测试的燃烧器改为 `json.parse("[" + "1,".repeat(1000000) + "1]")`（实测 build ~8ms +
parse ~95ms，全程单条原生调用链，slice 同样停在原生内不可抢占，且确定性不抛错）；删除 payload 形参与
`import re`。取消窗口语义本身零改动。

验证：四张守卫直接运行全 PASS（`test_co_cancel_{sleep,send,select,park}_window_race.al`）；coroutine
类别全量聚焦回归另行随批次运行。
