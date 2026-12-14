# Issue #376: [vm·高] for-range 单参特化无类型检查；内置调用打包歧义（仅关键字 sorted 按垃圾槽分发；≥2^20 字面量碰撞）

- **分类**: 编译器 lowering + VM（静默错误代码）
- **风险**: 高（`for i : range(2.5)` 循环 3 次、`range("x")` 静默 0 次；`sorted(key=f)` 把字符串槽当内置描述符按地址低字节分发——可能直接 exit(0)；百万元素字面量错码）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-02，提交 `48dac9a3`）

## 现象

1. 单参 `for i : range(n)` 特化为计数循环：边界未做 int 检查即进 `Compare LessThan`——float 边界数值比较通过（多循环）、str/bool/void 边界落入排序 false 后备（零次循环、无诊断）；与调用形式（TypeError）不一致；阴影名 `range` 也不解析（特化按拼写匹配）。
2. 内置调用 offset 打包：`(0 << 20) | 1` 与"位置 1 参"无法区分——`sorted(key=f)`/`sorted(reverse=true)` 被 VM 当位置 1 参调用，`crbegin()+1` 取到的槽是关键字名字符串，`GetIntrinsic()` 读其地址低字节（0/8/16…72 均是合法内置 id）→ 分发到 bool/dict/exit/… 随机内置（`exit` 直接退出进程）。
3. 容器字面量以元素数为 offset 发 `Inst_CallIntrin`：≥2^20 时高位被解码为 posCount（`[百万元素]` → posCount=1 的错误分发）。

## 影响

仅关键字的内置调用是合法源码；巨型字面量合法但罕见。分发到 `exit` 的形状使程序静默退出。

## 修复方向

打包格式修订（pos==0 时改用独立编码或专用 opcode）；VM 对可疑 offset 加合法性检查（栈槽非内置即 TypeError）；for-range 特化前做 int 静态校验或回退通用形式；编译器对 ≥2^20 字面量拒绝（指引拆分）。守卫：`sorted(key=)`/`sorted(reverse=)`、float/str 边界 for-range、（编译期）超大字面量拒绝。

## 修复记录（2026-12-02）

1. **打包歧义（子缺陷 2）**：`compiler.h` 引入 `kIntrinsicKwCallMark`（bit 62）标记位——`expr_call.cc` 裸内置调用 kw 形态 offset 加标记；`intrinsics.cc` InstCallIntrin 解码先验标记位（标记置位按 (pos<<20)|kw 解，否则按 plain argCount）；`jit/trace_recorder.cc` 对带标记 offset 显式 Abort（kw 内置调用不在循环白名单）。其余打包点（DoCallKw/CallMethodKw）本就是独立 opcode，无歧义，未动。实测 `sorted(key=kf)` 旧码分发到垃圾内置返回 "function"（type(kf)），新码 TypeError。
2. **≥2^20 字面量（子缺陷 3）**：标记位方案顺带解决——plain 解码不再以 `offset>>20` 判阈值，任意 argCount 精确。A/B：旧码 `[2^20 个 0]` 字面量 `len(a)` 得 int（非 list），新码 1048576 ✓。注：百万元素**运行期**构建约 90s（list 构建疑似二次方，独立潜在问题，未在本票处理；编译期仅 0.8s），套件 30s 预算装不下守卫，判别证据以本记录 + A/B 探针留存。
3. **for-range 特化（子缺陷 1）**：`stmt_control.cc` CompileForRangeSingle 边界快照后插运行时 int 守卫——`TypeCheck("int")` + JumpTrue 跳过；非 int 边界走真实 `range()` 调用（复用调用形态的 TypeError 文案与位置）；检测站点加阴影检查（镜像裸内置调用解析规则：functionShadowedIntrinsics_/moduleScopeShadowedIntrinsics_），阴影名不特化走通用路径。

守卫：`tests/control_flow/test_for_range_type_guard.al`（float/str/bool/动态 float 边界 → TypeError、int 边界计数正确、赋值阴影走用户函数）+ `tests/builtin/test_intrinsic_kw_dispatch.al`（mixed kw 排序正确、kw-only TypeError）。A/B 三臂判别。注：`function range(...)` 定义阴影仍走特化/内置是 #381 的已知缺口（影子集不登记 function/class 定义），本票使循环形态与调用形态一致。焦点回归 control_flow/builtin/basic/functions/jit/cache/class 全绿。
