# 434 — [compiler/medium] Recursive construction loses imported inherited defaults

分类：类编译。风险：中。日期：2026-12-07。状态：已独立复现，待修复。

跨模块继承的类在自身方法里构造同类实例时，继承属性的 void 默认值被当成没有默认值。同文件定义基类时通过。无外部应用和原生依赖。

复现文件为 `tests/class/test_recursive_inherited_defaults.al`，基类位于同目录 `recursive_default_base.al`。基类仅声明 `_parent = void`；派生类 Child 方法返回 Derived()，入口断言返回值类型。预期退出码 0。

在 macOS arm64 使用部署解释器执行：

```sh
AL_MEM_DEBUG=0 TMPDIR=/tmp timeout 120 "$AL_BIN" tests/class/test_recursive_inherited_defaults.al
```

实际退出码 1，诊断正文：

```text
initializer must provide value for attribute '_parent' (class 'Derived' has no default value)
```

错误指向 Child 内的 Derived()。入口构造不是报错位置。两个新文件不依赖已有缓存。对照将基类内联到同文件后，同一构造和断言通过。

建议检查导入基类默认值复制与派生类编译期间自身构造解析的元数据时序。验收包含跨模块与同文件对照、方法内部构造和外部构造、首次及缓存加载调用。不能要求应用显式传递基类私有属性，也不能通过外部工厂改写掩盖该合法写法。
