# 570 — [类/低] getattr 取不到跨模块继承的方法（hasattr 与直接调用均正常）

- **分类**: 类（方法解析与内建 getattr）/ 模块（跨模块继承）
- **风险**: 低（正确性缺陷，只影响 getattr 对跨模块继承方法的查找；hasattr、直接调用与
  同模块继承不受影响）
- **日期**: 2026-12-25
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-25 开发方修复完成，待审计方验收；修复记录见
  `reviews/issues/tofix_issue_570.md`）

## 现象（实测，macOS 本地，部署二进制 12-24 16:36 构建）

实例的类继承自另一个模块文件中定义的基类时，`getattr(instance, "M")` 抛
`AttributeError: class 'Sub' has no attribute 'M'`。同一实例上：

- 直接调用 `instance.M()` 正常返回；
- `hasattr(instance, "M")` 返回 true；
- `getattr` 能取到实例自身类里声明的方法，也能取到从该基类继承的字段；
- 基类与子类在同一个模块文件里时，`getattr` 能取到继承方法。

受影响的实际用法：按字符串名分发到继承来的方法。界面框架 AUI 的声明式层需要把一张
“动词表”映射到编辑器组件基类的方法上，按名称取方法即失败。现有的 hasattr 跨模块继承
复现（`tests/class/test_class_inherit_cross_module_hasattr.al`）只覆盖 hasattr。

## 复现

用例：`tests/class/test_class_inherit_cross_module_getattr_method.al`。

辅助模块：`tests/class/getattr_cross_module_inherit_lib.al`（基类 Base，声明方法 M）与
`tests/class/getattr_cross_module_inherit_sub.al`（导入 Base 并声明子类 Sub）。入口脚本
另声明继承 Base 的子类 EntrySub（含自身方法 Own）。

```
cd <checkout>
bash tests/run.sh --test class/test_class_inherit_cross_module_getattr_method.al
```

实测输出（用部署二进制直接运行该用例，退出码 1）：

```
[AL3001] tests/class/test_class_inherit_cross_module_getattr_method.al:32:8: AttributeError: class 'Sub' has no attribute 'M'
    assert(getattr(s1, "M") != void, "FAILED: getattr misses the method inherited by a module subclass")
```

复验（2026-12-25，部署二进制当日 12:34 构建，已含此前合入的修复）：同一用例在同一位置报同一错误，
缺陷仍在。

## 期望

getattr 与属性访问、hasattr 解析同一组成员。方法解析（规范 7.8.1）覆盖继承方法，跨模块
继承与同模块继承等价（规范 7.9），所以不论基类声明在哪个模块，`getattr(instance, "M")`
都应返回该方法。

## 可能方向（未读实现代码，仅由现象推断）

getattr 对方法的查找没有沿跨模块基类的继承链上行，而字段查找与 hasattr 走了完整的链；
同模块基类不受影响，差异疑似在导入类的基类表或方法表的表示方式上。

## 修复

根因：跨模块继承方法只做运行期链接（`LinkClassMethods` 写入类 Code 的
`methodTableFlat`），没有实例属性槽；属性读与 `hasattr` 有方法表回退，`getattr` 没有。
修复以共享助手 `IsClassMethod`/`FindClassMethodValue` 收敛三处（hasattr、getattr、
属性读方法值慢路径），`dir`/`vars` 枚举补上方法表项——修复前实测二者对跨模块方法
返回空，与反射内建同存储读取的规范不符。细节与验证记录见
`reviews/issues/tofix_issue_570.md`。

## 验证

复现用例扩展派发与 `dir`/`vars` 断言后 PASS；聚焦回归 class/module/coroutine/
functions 1371 项、cross_module_import 48 项、SPEC 473 项全绿（macOS，2026-12-25）。
