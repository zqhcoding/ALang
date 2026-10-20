#196 — [gc/regression] benchmark/string/trim_count 挂起：f13f2aee 引入，release 100% 复现

- 类别：性能/挂起回归
- 风险：高（基准套件验证阶段被阻断；任何 trim/count 高频循环在 release 构建下疑似同样受影响）
- 日期：2026-10-20
- 状态：待修（定位到引入提交，未修）

## 观察到的行为

`benchmark/string/trim_count.al`（1M 次 `s.trim()` + `s.count("hello")` 循环）
在 release 构建下无限挂起（>120s 无输出、无 CPU 完成迹象），同一构建上其余
35+ 条基准（含 string/char_at、concat、find、replace 等）全部通过且单条
~6ms。Debug+ASan 构建下未单独复现（套件未跑完，不排除同问题）。

## 二分（release 构建，`--bytecode-cache=disable`，timeout 60s）

| 提交 | 结果 |
|---|---|
| 88652815 fix(gc): trace class-init var snapshots as mark roots | 通过（输出 32000000，exit 0） |
| **f13f2aee fix(gc): abort with forensics on double-retired slab buffers** | **挂起（exit 124）** |
| 333c3221 fix(vm): own attr values before the stack assign frees the receiver（HEAD） | 挂起（exit 124） |

 channelSelect 会合化改动（工作区）与该挂起无关：stash 前后结果一致。

## 复现命令

```sh
bash build.sh    # release
timeout 60 output/bin/al --bytecode-cache=disable benchmark/string/trim_count.al
# 预期 ~1-3s 输出 32000000；当前挂起
```

## 根因方向

f13f2aee 的双重退役取证路径（slab free-push 环 / mprotect 只读陷阱 /
ref-ring 记录）在 1M 次字符串分配循环中触发误报或自旋——嫌疑集中在
free-push 记录与分配热路径的互斥，或双退役判定的保守重试。建议在该提交
的取证代码上做二分插桩，配合 `AL_SWEEPLIVE_ECHO`/slab 统计观察循环内的
slab 操作序列。

## 影响

- 基准套件（benchmark/run.sh）验证阶段在 trim_count 处永久阻塞，
  任何依赖它的无回归门槛当前不可用。
- channelSelect 会合化提交的基准门槛因此以 select 专属 churn 测试
  （test_co_channel_select_churn_scaled 等，三模式通过）替代佐证。
