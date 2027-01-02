# 431 — [compiler/高] 跨模块继承的方法在 hasattr 上不可见，entry 脚本子类完全无法分发

- 分类：类继承（跨模块）与方法反射。
- 风险：高。反射视图损坏（hasattr 恒 false）；入口脚本子类调用继承方法直接抛 AttributeError，类不可用。下游覆盖式弹层协议依赖该反射做能力探测，已实测失效。
- 日期：2026-12-04。
- 状态：resolved（2027-01-02 审计方验收通过）
- 原状态记录：tofix（2026-12-04 开发方修复完成，待审计方验收；2027-01-01 开发方补建修复单 `reviews/issues/tofix_issue_431_resolved.md` 并复核守卫）。原记录：open，已由部署解释器独立复现。

## 复现测试用例

`tests/class/test_class_inherit_cross_module_hasattr.al`（守卫用例，当前红，断言即缺陷本身）+ 父类模块 `tests/class/hasattr_cross_module_inherit_lib.al`。部署二进制首次运行（无字节码缓存）即复现，与缓存无关。

最小变体输出：

```
module-sub hasattr M: false
module-sub call M: 1
entry-sub hasattr M: false
```

随后 `s2.M()` 抛 `AttributeError: class 'Sub' has no method 'M'`（入口子类方法分发失败）。

## SPEC 引用与实际结果

`A_LANG_SPECIFICATION.md` §7.9 明文"跨模块继承……与同模块继承完全一致"；§7.8.1 方法解析覆盖"声明方法（含继承）"；hasattr 与属性访问读同一存储（§7.11 反射）。同模块继承三项全部满足（实测通过）；跨模块反射与 entry 分发均违反。

## 源码证据

`lang/c/compiler/stmt_class.cc`：

- 同模块块（约 239-245 行）：把父类 code entry 的 `classMethodNames` 与 `classAttrNames` 传播进子类，继承方法进入子类方法名集合，hasattr 与分发一致。
- 跨模块块（约 289-313 行）：只遍历父类 symbols 导入**属性**（`classAttrs`），对 `classMethodNames.count(sym) > 0` 显式 `continue`（"Skip methods"）。继承方法从未进入子类的类方法名集合，反射视图因此缺失。
- entry 脚本子类更进一步：方法表合并整体缺失，分发本身失败。

## 下游影响（实测）

AUI 覆盖式弹层关闭协议依赖 `hasattr(top, "DismissAnchors")` 做能力探测（`aui/app/host.al` 的 OverlayShield），跨模块子类上恒为 false，锚点协议被跳过，菜单栏标题点击的切换语义退化为"外部点击关闭"。module-sub 的方法调用本体正确，仅反射面损坏；entry 子类完全不可用。

## 根因方向

跨模块继承的类构建路径（编译器 stmt_class.cc 跨模块基类处理）未把父类方法名并入子类 `classMethodNames`，实例反射视图与方法分发应共用同一方法表；entry 脚本子类的跨模块基类处理需走同一合并路径。修复后 hasattr 与继承方法分发对跨模块继承行为一致。

## 验收

复现测试转绿；`hasattr` 对跨模块继承方法返回 true；entry 脚本子类可调用导入父类方法；同模块继承既有行为不回归。

## 修复记录（2026-12-04）

状态：tofix，等待审计方验收。两处修复使两个失效面（反射缺失、entry 子类分发失败）闭合，代码提交见本节末尾。

1. 编译器跨模块继承：stmt_class.cc 的跨模块基类处理把父类 classMethodNames 并入子类集合（原只导入属性、对方法显式跳过）——方法名进入子类方法表构建路径，entry 脚本子类的继承方法分发恢复（原 `s2.M()` 抛 AttributeError）。
2. 运行时反射：HasObjectAttr 在实例属性（flatAttrs + attrs 哈希）未命中时回退类方法表（methodTableFlat，含 LinkClassMethods 运行时链接的跨模块继承项）——与属性读取共用同一存储（属性读取本就走方法表回退），hasattr 与 `s.M` 判定一致；跨模块继承方法永不落实例属性槽，原实现反射面恒缺。

验证：守卫 `tests/class/test_class_inherit_cross_module_hasattr.al` 转绿（module-sub 与 entry-sub 的 hasattr 与调用全部通过）；聚焦回归 class+functions+SPEC 131/131 ×2 全绿（同模块继承行为无回归）。

代码提交 `ad428b407`。2027-01-01 复核：守卫 `tests/class/test_class_inherit_cross_module_hasattr.al` 直跑通过，退出码 0；
`bash tests/run.sh --only class,module,functions --fresh` 三个模式轮各 204/204。修复单见 `reviews/issues/tofix_issue_431_resolved.md`。
