# 435 — [compiler/medium] Module loop binding reads the intrinsic instead of the element

分类：编译器名称解析。风险：中。日期：2026-12-07。状态：已独立复现，待修复。

## 现象与契约

模块级 `for id : ["open", "save"]` 的循环体读取 id，结果是 id 内置函数对象，而非当前字符串。
循环应将当前元素绑定到元素变量。语言规范“内置符号遮蔽与类方法重名”也明确模块级变量绑定可以覆盖内置函数。
实际列表中两个元素均为内置函数，第一次断言失败。预期两个字符串依次保存，退出码 0。

## 复现

独立用例：`tests/control_flow/test_for_intrinsic_name_binding.al`，无导入和应用依赖。

```al
values = []
for id : ["open", "save"] {
    values.append(id)
}
assert(values[0] == "open", "loop binding must shadow the intrinsic")
assert(values[1] == "save", "each iteration must update the binding")
```

macOS arm64，使用部署解释器；AL_BIN 指向 output/bin/al：

```sh
AL_MEM_DEBUG=0 TMPDIR=/tmp timeout 120 "$AL_BIN" tests/control_flow/test_for_intrinsic_name_binding.al
```

实际退出码 1，诊断正文：`AssertionError: loop binding must shadow the intrinsic`。
无标准库依赖；首次新建入口同样复现。观察列表元素为 intrinsic 而非 str。

## 根因方向及验收

检查模块级循环目标绑定是否登记内置名称遮蔽，以及循环体读取是否仍走内置符号快路。
普通非内置元素变量取得正确字符串，问题与循环目标名字冲突相关。
不能要求调用方换名规避合法绑定。验收涵盖循环内读取、元素收集、循环后可见值、
与普通模块级赋值的遮蔽一致性、首次编译和缓存加载行为。
