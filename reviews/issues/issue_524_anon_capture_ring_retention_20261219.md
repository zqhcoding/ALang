# Issue #524: [compiler/gc·高] 匿名函数自引用环绕过全部环守卫，每次创建约 130 字节进程内存线性滞留（#487 声称消除的环仍可构造）

- 类别：编译器/GC
- 风险：高（具名互递归被 AL2001 拒绝后，用户的自然替代写法——一侧匿名化——静默滞留内存；长驻程序无界增长）
- 日期：2026-12-19
- 状态：resolved（2027-01-02 审计方验收通过）
- 原状态记录：tofix（2026-12-19 开发方修复完成，待审计方验收；修复记录见 reviews/issues/tofix_issue_524_resolved.md）

## 现象（实测，macOS arm64 release，/usr/bin/time 峰值 RSS 对照）

```al
function MakeSelfRef() {
    f = function() { return f }
    return f
}
i = 0
while i < 100000 { g = MakeSelfRef(); i += 1 }
```

- 泄漏形状 100k：峰值 RSS 42.7MB；对照（闭包体改 `return 1`）：29.8MB → 约 129B/创建。
- 线性无平台期：600k 形状 107.1MB（+64.4MB/500k = 同速率），无回收拐点。
- 具名/匿名互递归对（一侧匿名绕过 AL2001）同族：约 201B/对滞留，程序本身运行结果正确。
- gc.liveCount 与 gc.collect("full") 后不反映泄漏（GC 对象已释放）——滞留在 C++ 侧（自引用 upvalue cell/闭包锚的销毁链缺口），与 rssKb 线性对应。

## 与 #487 的关系

#487 把具名形状编译为 LoadSelf（无环）、把具名互递归改为编译期拒绝。检测器（nestedFuncDefs）只登记具名定义，匿名函数赋给局部后的持有者绑定不可见：整条守卫对匿名形状不生效。实测证明匿名形状的环真实存在且不被回收——拒绝理由（"can never be freed"）对匿名形状同样成立，却放行。

## 复现测试用例

`tests/error/test_anon_capture_ring_leak_free.al`（守卫已写入仓库，当前 RED：40000 次匿名自引用搅动 rssKb 增量超阈值；GC live 数不反映该泄漏，故守卫用进程驻留口径）。

## SPEC 引用

§6.5（嵌套函数捕获与替代写法指引——匿名持有者形态未记载）。

## 源码证据

`lang/c/compiler/stmt_assign.cc:1560`（nestedFuncDefs 只登记具名函数）；`lang/c/compiler/expr_name.cc:269`（LoadSelf 规则只命中具名嵌套函数）；匿名闭包环的销毁链缺口（upvalue cell 指回闭包持有局部）在 `lang/c/vm` 的 upvalue/cell 释放路径（ReapDeadUpvalues 与 ~FrameCaptureCells 的配对）。

## 影响

AL2001 的错误信息引导用户"传参替代"；最自然的机械替代（一侧改匿名赋值）落进本缺陷，静默滞留。

## 修复方向

短期：匿名持有者绑定并入环检测（赋值目标 = 匿名函数定义的持有名），与具名同判；中期：修复匿名环的销毁链（cell→closure→local 槽的释放配对），使匿名环可被 cycle 收集器回收，SPEC §6.5 补匿名形态说明。
