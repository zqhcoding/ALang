# Issue #534: [cache·中] 跨模块类继承布局下"删源仅存 .alc"回退执行损坏的字节码（属性丢失 AttributeError）

- 类别：字节码缓存
- 风险：中（既非正确执行也非干净拒绝；诊断指向已删除源路径）
- 日期：2026-12-19
- 状态：open（审计方新立；#384 残留）

## 现象（实测，macOS arm64 release，scratch 工程三文件）

proj/base.al（class Base { level = 42; function lv() }）、proj/child.al（class Child(Base) {}）、proj/main.al（调用 Child().lv()）：

- 热缓存两跑：`LV=42` 正常。
- `rm base.al`（保留 .alc）后再跑：`[AL3001] proj/base.al:4:16: AttributeError: class 'Child' has no attribute 'level'`（rc=1）——陈旧字节码以损坏的继承属性布局执行；诊断还引用已删除的源路径。
- 普通布局（导入读全局/函数）同步骤回退正常——损坏仅限跨模块类继承布局，恰是 #384 项 1 依赖指纹修复针对的形态。

## 复现测试用例

`tests/cache/test_cache_alc_only_inherited_layout.al`（守卫已写入仓库，当前 RED：`alc-only fallback corrupted the inherited layout`）。

## SPEC 引用

§26（缓存：源删除后的行为需定论——正确执行陈旧码或引导性拒绝，二选一，现行为都不算）。

## 源码证据

`lang/c/vm/bytecode_cache.cc` 的仅缓存回退装载与 `lang/c/compiler` 的继承属性布局合并（InheritAttrInit 载体在仅缓存路径缺失）。

## 修复方向

仅缓存装载对继承布局做完整性校验（基类属性布局槽位与子类合并记录一致），不一致即拒绝并给出引导性错误（"缓存过期，源码缺失"）；SPEC 补定论。
