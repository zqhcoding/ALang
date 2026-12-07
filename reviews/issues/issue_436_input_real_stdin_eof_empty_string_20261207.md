# 436 — [vm/高] input() 真实 stdin EOF 返回空串，read-until-void 循环无限自旋

- **分类**: VM 内置函数（input/readLine 原语族）
- **风险**: 高（EOF 哨兵失效：管道/文件输入的 while-until-void 循环永不停，进程挂死；os.spawn 双向管道形状、stdbuf 类宿主均触发）
- **日期**: 2026-12-07
- **状态**: resolved（2026-12-07 修复落树，os/pty/signal/sys/time/debug/logging 批次验证中经 tests/os/test_os_spawn_pipes.al 形状 5 暴露）

## 现象（实测）

`al --code` 循环 `l = input(); if type(l).name != "str" { break }`，stdin 为管道、写入 `a\nb\n` 后关闭：EOF 后 `input()` 持续返回 `""`（str），循环永不 break，输出无限 `echo:`，进程挂死（>40MB 输出后手工终止）。

- 预期：EOF 返回 `void`（SPEC「EOF 返回 void」），循环终止，退出码 0
- 实际：`input()` 在 EOF 返回 `""`，`type(l).name == "str"` 恒真

既有守卫 `tests/io/test_stdin_devnull_eof.al` 断言 `input at EOF must map to void`（`< /dev/null` 字符设备路径），`tests/io/test_feedInput.al` 断言 feedInput(void) 关闭路径——但真实管道 EOF 路径此前无守卫，聚焦回归（builtin/coroutine 类）不触及 io/os 类，因此前一内置批次引入回归后未被当场拦截。

## 根因

内置批次将 `input()` 的空行语义从 void 改为 `""`（与 EOF 哨兵区分，SPEC 同步）。推断函数 `inferInputType` 把空串产出为 `Slot::String("")`，而两条真实 stdin 读取路径（`StdinReadsSync` 同步路径与事件循环回退路径）在剥除换行**之后**才调用推断——EOF（零字节，剥换行后为 ""）与真实空行（换行符剥除后为 ""）在剥除点坍缩为同一形态，全部落进空行分支返回 `""`。队列消费路径（kLine/kEof 显式区分）不受影响。

## 修复

两条真实读取路径改为**先判原始长度**：`ReadInputLine()` 零字节 → `void`（EOF）；非空才剥换行并推断（真实空行仍携带换行符，剥除后为 ""，语义保留）。与 readLine 的 keep-terminator 契约（"EOF with no bytes maps to void"）对齐。

## 复现与验证

```sh
# 修复前：无限 echo: 自旋；修复后：echo:a echo:b 后退出码 0
printf 'a\nb\n' | timeout 15 "$AL_BIN" --code 'while true {
  l = input()
  if type(l).name != "str" {
    break
  }
  print("echo:" + l)
}'
# 空行与 EOF 语义并存
printf 'a\n\nb\n' | "$AL_BIN" --code 'while true {
  l = input()
  if l == void { break }
  print(%"repr:{l}:t{type(l).name}")
}'
```

守卫：`tests/os/test_os_spawn_pipes.al` 形状 5（spawn 子进程 stdin EOF 退出码 0）转绿；`tests/io/test_stdin_devnull_eof.al`（input EOF→void，真实字符设备路径）与 `tests/io/test_feedInput.al`（队列 EOF 路径）保持全绿。聚焦回归 debug/logging/sys/time/os/signal/pty/io/class 八类四轮全绿。
