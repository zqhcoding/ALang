# Issue #534: [cache·中] 跨模块类继承布局下"删源仅存 .alc"回退执行损坏的字节码（属性丢失 AttributeError）

- 类别：字节码缓存
- 风险：中（既非正确执行也非干净拒绝；诊断指向已删除源路径）
- 日期：2026-12-19
- 状态：tofix（2026-12-30 开发方补齐文档阻塞项，待审计方验收；此前：2026-12-30 审计方验收不通过）
- 原状态记录：tofix（2026-12-22 开发方修复完成，待审计方验收。取证更正：两条加载路径的运行时行为一致，根因是编译器对"无源 .alc"模块只登记最小信息，跨模块继承的属性合并在编译期被静默跳过、缓存保存了未合并布局；修复为无源 .alc 分支完整加载缓存并登记类代码与指纹，修复记录见 reviews/issues/tofix_issue_534.md）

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

## 2026-12-20 开发方取证（部分推进，守卫仍红，修复未落地）

守卫场景逐帧日志（AL_LOG_LEVEL=debug）定界：

- 加载布局完全一致：warm 与删源运行都是 child@1（2 codes）、base@3（3 codes）——
  不是索引漂移。
- 唯一差异是 base 的加载分支：warm 走 `import.cc:238`（带源 cache 路径），删源走
  `import.cc:185`（`LoadAlcBytecode(alcFile, moduleName)` 两参独立 .alc 路径）。
- 失败序列：base 的类定义执行、`StoreGlobal Base = class` 落在 base 模块全局之后，
  child 体内 `import base.Base as Base` 的绑定 LoadAttr 读到 `<invalid>`
  （`attr.cc:788 Loaded attr: Base = <invalid>`）——base 命名空间此刻没有 `Base`；
  child 的 `class Child(Base)` 以无效父类**静默**定义（无继承成员），随后
  `this.level` 报 AttributeError。warm 运行同一序列绑定成功。
- 定位结论：两参独立加载分支的模块体全局→命名空间 attrs 镜像（或 import 绑定
  指令的模块解析面）与带源 cache 分支存在行为差，绑定读空后父类静默丢失是
  "no attribute" 错误的直接机制。

修复方向（未落地）：对齐两分支的镜像/绑定行为（根因面），或按单内建议在
cache-only 加载校验继承布局完整性后给引导性拒绝（防御面）。继续 open。
