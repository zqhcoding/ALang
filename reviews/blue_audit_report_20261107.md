# 审计方报告：全部问题单修复验收 + 近两周提交审计（2026-11-07）

> 执行者：审计方。范围与裁定：29 张 tofix 单全量验收 + open 单台账核对 + 2026-10-24..11-07
> 全部 378 提交分类审计（RC-only/GC 族与 LSP（Language Server Protocol）族逐 diff 深审）。裁定基线（会话确认）：
> 平台受限单以代码审阅验收；回归门禁只跑聚焦套件；台账编号冲突立即改号归一；产出分批提交。

## 1. 修复验收（29 张 tofix 全部闭环 → resolved）

**A 组·本机守卫终验（22 张）**：聚焦套件全绿。gc 56/56 ×5 轮、coroutine 174/174 ×4、
eventloop+socket 25/25 ×4、class+parser 79/79 ×3、lsp 19/19 ×3、lexer/error/exception/jit
192/192 ×3、os/functions 76/76 ×3；mem_suite 29/29（cycle 门，fs_finalize /
rc_grow_drop / rc_intrinsic_churn / deep_return_forest / coro_lifecycle 全 PASS）。
单据：#185 #186 #188 #189 #192 #193 #194 #195 #196 #197 #198 #202 #207 #227 #228 #240(→#271)
#256 #257 #258 #259 #265 #270(原#266)。

**B 组·平台受限按代码审阅验收（7 张）**：#141（写者类经 #164 闭合；下游 FA soak（长时间运行稳定性测试）待实机）、
#167（归因反转定案 + 重写守卫本机绿）、#171（共享 retainer 注册表；下游 A/B（对照试验）受 atui 漂移）、
#173（macOS 守卫直跑绿；Windows 平台待实机）、#183（record-vs-keystroke；Windows 主机全绿在案）、
#260（Ubuntu 主机 x86-64 三守卫在案 + 本机 arm64 绿；Windows 主机终验待）、#261（Windows 主机四脸在案 + 本机 POSIX 零回归）。
待补的实机项已逐一注明在 resolved 档案内。

**C 组·台账核对**：#224 #231 #233 #234 #239（issue 单已 resolved、台账行 stale）同步状态列
并补建 tofix 档案 5 张 + #146 档案补建；#137 状态行对齐（10-26 已更名为 resolved）。
**维持 open**：#134 #172 #177（原机制已由 #195 消除，新形态 open）#178 #201 #218 #221
#240（watchdog 诊断功能，本轮补建档案单）#241 #253 #262 #263 #264 #267 #268。

## 2. 台账归一（编号冲突清零）

- **#266 双号**：LSP didchange parse-pool 的 UAF（use-after-free，释放后访问）单重编 **#270**（tofix 档案同步；#266 归属
  FULL 门 key_member 单）；
- **#100 双单**：app_kernel_large_pipe 与 #262 是同一缺陷的两张单，证据并入 **#262**（含
  2026-11-07 受控对照复确认一节），撞号文件删除；
- **#240 撞号**：socket teardown 单（11-02 已建档）重编 **#271**；watchdog 诊断功能（11-01
  仅有台账行、无档案文件）补建档案单，占用 #240；
- **台账漏登**：#266(full_mode)/#268/#269 三单漏登 summary，补录状态行；
- 现状：`issue_*` 文件号与台账一一对应，无重复占用。

## 3. 两周提交审计（378 提交）

### 3.1 RC-only/GC 族（~22 提交，逐 diff + 实测）

- **模式选择器（`433d98f0`/`61c00cc0`）**：default/rc/full/cycle 四形态矩阵结果一致
  （岛（成环结构）存活 1996，回收语义一致）；非法值 fail-fast（立即报错停止）为 SPEC §18.2 明文
  （「静默选错收集器会使内存判定失效」）。**观察项 O-1**：报错走 SIGABRT + 全量崩溃转储
  （SPEC 文字为「报错退出」），env 笔误会污染现场排查通道；建议开发方权衡 exit(2) 或校准 SPEC 措辞；
- **弱引用注册表（`87fc1fdf`）**：shard 锁序审读通过。清除侧（kWeakDyingFlag 先置 +
  ClearTarget 先于级联/DeferFree）与升级侧（锁下重读 + 标志位 + rc==0 三重拒绝）的三个
  窗口顺序均闭合；`FreeObject` 汇聚点覆盖收集器释放路径（gc.cc:576）；`weakData` 生命周期
  （析构 + 双 FreeObject 站点 delete）覆盖；interned 无单位交接与 Slot 构造单位收支
  平衡核验成立；
- **M:N 竞态抖动**：6 协程 ×4000 轮做 weakref churn（反复创建并丢弃对象）、死亡、升级，
  三轮合计 3×24000 次操作，零异常；
- **`38788633`（drain-only 逐轮回收失效 upvalue）**：修复论证成立。rc 模式下逃逸闭包捕获图中
  ~600k 个对象未回收驻留，改为轮内回收；守卫 test_gc_vm_mechanics_rc 在套件绿；
- **弱引用三形态测试**：test_gc_weak_attr / test_gc_weak_containers 全绿。**发现 #272**
  （弱容器的算子接口缺失：下标读/写 + WeakSet 直接 for-in 被 TypeError 拒绝，SPEC §15.5
  示例原文即失败。已建 RED 守卫 `tests/gc/test_gc_weak_container_operators.al`）；
- **`7251a292`/`67c72e42`/`d28f957d`**（现场排查与门禁改动）：review 无异常。

### 3.2 LSP 族（~32 提交，逐 diff + 实测）

- **增量同步（`3eef04f6`）**：逐 change 演进文本 + LineTable/CharColToByteCol 双向界检
  + startOff>endOff 拒绝，审读通过。越界 change 跳过（保文本一致）为合理取舍。注：
  LSP 规范允许 clamp（截断到合法范围），静默 skip 或掩盖客户端 bug，列为观察项。
  空文档首编辑、全量替换混排按序应用，语义正确；
- **CJK（中日韩文字）/多字节**：服务端字节级探针全绿（didOpen 诊断 / 字节列 19 增量 splice /
  documentSymbol）。**发现 #274**：缺陷在测试助手 `lsp_client.al`（Content-Length 按
  码点计数，`.len` ≠ `.byteLen`），套件零非 ASCII 覆盖。守卫
  `tests/lsp/test_lsp_cjk_frame.al`（字节级修正帧）锁定服务端行为；
- **watcher（`186023a1`）/ hierarchy（`8ff0bcfa`）/ navigation（`9f068e0d`）**：
  索引只读消费 + 平台后端线程实现 review 通过；#270 的 UAF 修复（`ecbfee77`）已随验收闭环；
- 套件：lsp 19/19 ×3 轮全绿。

### 3.3 前端容器化 + 内核回归（5 提交）

- 错误恢复 `41a9dcb4` **CLI 门控确认**（`SetErrorRecovery` 仅 tooling facade 开启；
  diff + 探针双证）；malformed（畸形输入）用例集 10 形态（括号/引号/import/for/class 等）经 `al`
  全部 rc=1 优雅报错，零崩溃零挂起；
- 内核类别回归：lexer/error/exception/jit 192/192 ×3、class/parser 79/79 ×3 全绿；
- **发现 #275**：malformed 用例集暴露 `class A { x = }` 静默接受且属性消失（模块级同形
  会正确报错）；基线对照（1f625c78 工作树构建）证实问题早于本审计窗口，属既有缺陷，已立单；RED
  守卫 `tests/class/test_class_attr_empty_initializer_reject.al`。

### 3.4 其余风险抽审（jit/vm/fs/os/http）

`836a93e7`（录制期 taken-branch 跟随）/`f5867cf0`/`cc042e38`（x86 guard/arg）：jit 65/65
×3 在案，套件 jit 类绿；`f054b1c5`（native 异常逃逸清洁化）exception 类绿；
`969f0aca`（upvalue 关闭串行化）coroutine 类 174/174 ×4 绿；`9b6d77be`（scanDir 改名）
SPEC §12.3/§12.3.x 已同步（grep 核验）；`15b7bb2c`（stdin 键击门控）随 #183 验收；
`c630fdb4`（staged wake 注销）随 #269 闭环。未发现新增缺陷。

## 4. 观察项（未立单）

- **O-1**：`AL_GC_MODE`/`AL_GC_STATS` 非法值 fail-fast 为 SPEC 明文，但实现为 SIGABRT +
  全量崩溃转储，env 笔误会污染现场排查通道；建议开发方定夺（改为干净 exit(2)，或在 SPEC
  措辞中补「转储」说明）。
- **O-2**：`var` 非关键字，类体内 `var x` 被解析为属性 `var`（初始化器 `x`），触发误导性
  「initializer must provide value for attribute 'var'」报错；语言本身没有 `var`，可按 AGENTS.md
  对 snake_case 的同款「引导性报错」方式处置（低优先级的 DX（开发者体验）项）。
- **O-3**：增量同步的越界 change 被静默 skip（LSP 规范允许 clamp），属可观测性取舍，建议
  debug 日志加一行注记。

## 5. 门禁数据（聚焦套件裁定）

gc 56/56×5、coroutine 174/174×4、eventloop+socket 25/25×4、class+parser 79/79×3、
lexer/error/exception/jit 192/192×3、os/functions 76/76×3、lsp 19/19×3、
mem_suite 29/29，单测复核（wg pin / cjk frame / weak operators）各 ×2 全绿。
未跑全量套件与 benchmark（会话裁定只跑聚焦套件）。benchmark 相关内容本轮无 perf 改动，无回归义务。

## 6. 遗留与移交

- 新立案 4 张全部 open，待开发方：**#272**（弱容器算子接口缺失，RED）/ **#273**（wg 在故障场景下
  挂死，spec-ambiguous，定案建议写在单内）/ **#274**（lsp 助手计长 + CJK 守卫已绿）/ **#275**
  （类体空初始化器静默接受，RED，既有）；
- 平台待补项：#141 FA soak / #171 下游 A/B（受 atui 漂移）/ #173 #260 Windows 实机；
- 观察项 O-1/O-2/O-3 供开发方裁量。
