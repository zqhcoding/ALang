# tofix_issue_193 — 类字段初始化器调用 ALang 函数：初始化帧派发注册表未归还（两段修复）

## 根因（最终定案，两层）

第一层（`621ecfc8` 已修）：`VM::RunClassInit()` 的嵌套解释循环只跟踪初始化帧。
对 ALang 函数，`DoCall → CallCode` 只压入被调帧，函数体由外层主派发循环驱动；
嵌套循环下一轮把被调帧的 pc（=0）当作类初始化指令游标重放，触发
`InstStoreLocal offset < LocalSyms().size()` 内部检查。修复方式：派发每条指令后
drain 多出来的帧（就地执行被调帧直至返回），让 `InstReturnVal` 把结果落在
初始化帧操作数栈上。

第二层（本次补齐，提交 `a9e72f2e`）：drain 循环经 `E().AnchorIP()` 把
`E().ip_`/`E().ipEnd_` 重新指向初始化帧/被调帧；`InstNewObject` 弹出初始化帧时
**只恢复 `E().frame_`，没有重新设定派发寄存器**：这是全部 `PopFrame` 站点中唯一
缺 `AnchorIP()` 的一处。热内层循环以 `E().ip_` 连续性为前提，于是会从初始化
指令流被中断的位置继续执行：对调用方帧跑 `BinaryAddConst`，把刚构造的对象当 lhs
读走 → `'object' and 'str' cannot be added`（守卫用例的确证症状；初始化器
无拼接的形态因初始化代码恰好耗尽而侥幸通过）。

字面量初始化器与原生调用初始化器不受影响：前者不进 drain，后者不压帧、
不触发 AnchorIP。

## 修复内容

- `lang/c/vm/core/ops/class_ops.cc`：`InstNewObject` 弹出初始化帧后补
  `E().AnchorIP()`（与其余全部 PopFrame 站点对齐）。

## 验证记录（2026-10-20）

- 守卫转绿：`tests/class/cross_module_import/test_class_attr_init_module_fn_call.al`
  rc=0（修复前主轮/单 worker 轮固定红，错误 `'object' and 'str' cannot be added`）。
- 最小复现矩阵：模块别名/符号别名 × 有无拼接 × 临时接收者读容器属性，6/6 rc=0。
- 聚焦回归：`bash tests/run.sh --only class,jit,functions,coroutine --fresh`
  双轮全绿（主轮 443/443，单 worker 443/443，stress 255/255）。
- 全量门禁随批次统一执行。

## 状态

tofix（等待蓝军验收）
