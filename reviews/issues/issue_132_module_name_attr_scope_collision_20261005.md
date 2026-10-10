# Issue #132 — [编译器/高] 函数作用域内：属性名与导入模块同名的属性读之后，模块名被编译为幻影局部槽位

- **分类**: 编译器作用域（函数内名字解析 × 属性名符号注册 × LoadGlobal/LoadLocal 绑定）
- **风险**: **高**（确定性误编译，无诊断：函数体内出现 `x = obj.<attr>` 且 `<attr>` 恰与某个导入模块同名后，
  后续所有对该模块的名字引用被编译成 `LoadLocal`——指向一个从未写入的局部槽位。运行期读到调用帧残留值，
  典型表现为 `TypeError: expected object slot for LoadAttr, got: str`；残留值恰为对象时则是**静默错误行为**。
  顶层不受影响，仅函数作用域）
- **日期**: 2026-10-05
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫转绿 + 全量套件）；原记录 2026-10-05，见 `tofix_issue_132_resolved.md`）
- **发现途径**: 下游 ATUI 测试 `tests/ut/ut_core_style.al`（UT-STY-005）在 Windows 上稳定失败；
  蒸馏后与 JIT/字节码缓存/平台无关（`-j=disable` 同样失败）。

## 最小复现（确定性，两个文件）

`style.al`（模块名 `style` 与类属性名 `style` 相同——触发条件的一部分）：

```al
class Obj {
    style = ""
}
```

`min.al`：

```al
import style

function Repro() {
    obj = style.Obj()
    x = obj.style          # 属性读，属性名与模块名相同
    return style.Obj()     # 此处 style 被误编译为 LoadLocal
}

try {
    o = Repro()
    println("fn: no throw")
} catch e {
    println("fn: THREW " + str(e))
}
```

实测输出（`output/bin/al min.al`）：

```
fn: THREW min.al:7:11: TypeError: expected object slot for LoadAttr, got: str
```

**边界**：
- 顶层执行相同序列**不触发**（名字解析正确走 LoadGlobal）。
- 去掉中间的属性读（`x = obj.style`）不触发；属性读是必需的。
- 第二次模块访问是否带 kwargs、类调用还是属性访问均触发。
- 触发点不要求属性读所在行绑定同名局部（`println("mid " + child.style)` 内联拼接同样触发）。
- 模块名与属性名不同名（如模块 `style_lib` + 属性 `style`）不触发——同名是触发条件。
- `-j=disable`、清除 `.alc` 缓存后均复现；与平台无关的编译期名字解析问题。

## 字节码证据（`al -c`，蒸馏自 ATUI UT-STY-005 的函数）

```text
22      0       LoadGlobal      115 (style)      ← 首次模块引用：正确
        1       LoadAttr        1 (BorderSpec)
        ...
25      23      LoadAttr        5 (style)        ← 属性读 r.style（符号表注册了 5=style）
        ...
27      38      LoadLocal       5 (symbol:style) ← 同名模块引用被翻转为 LoadLocal！
        39      LoadAttr        1 (BorderSpec)
        42      DoCallKw        posCount=0 kwPairCount=1
symbols:
5       style                                    ← 幻影局部：无任何 StoreLocal 写入槽位 5
```

槽位 5 从未被赋值；运行期读到调用帧残留值（前次调用的 kwarg 字符串）→ `LoadAttr` 收到 str → TypeError。
若残留值恰好是对象，则表现为静默读取错误对象（数据正确性风险）。

## 根因方向

1. 编译器为函数维护的符号表中，**属性名**（`LoadAttr` 操作数名）与**局部名**共用一份注册路径：
   函数体内出现 `expr.style` 属性读后，`style` 进入了局部符号表（symbols 列表可见 `5 style`）。
2. 此后的名字解析对 `style` 命中局部符号，直接发射 `LoadLocal`，不再回落到模块/全局符号——
   尽管该名字从未作为赋值目标或形参出现过（幻影局部）。
3. 修复方向：属性名注册只应进入属性名常量池，不应进入局部名字空间；或名字解析时校验该局部符号
   存在真实的绑定（赋值目标/形参/for 变量），否则回落 LoadGlobal。前者更彻底。

## 影响面

- 任何"导入模块名与所访问对象属性名同名"的下游代码（常见命名如 `style.x`、`text.fg`、`image.data`），
  函数体内一次属性读即让同函数内后续全部同名模块访问失效。
- 失败形态以 TypeError 为主，但残留值恰为对象时静默错绑，属数据正确性风险。

## 复现命令

```bash
cd <本单附件目录或任意临时目录>
output/bin/al min.al        # 期望: fn: no throw / 实测: fn: THREW ... LoadAttr, got: str
output/bin/al -c min.al     # 字节码中可见 LoadLocal (symbol:style)
```

守卫测试已随修复落盘：`tests/module/test_module_name_attr_collision_scope.al` +
夹具 `tests/module/style.al`（类实例化 / kw 实例化 / 模块函数调用 / 裸名绑定四种形状 + 顶层对照）。
修复记录见 `tofix_issue_132_resolved.md`。
