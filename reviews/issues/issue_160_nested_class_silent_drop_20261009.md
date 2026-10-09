# Issue #160 — [parser/class/低] `class A { class B {} }` 嵌套类定义静默丢弃

- **分类**: 解析/类语义（类体内嵌类定义 × 静默丢弃畸形语法）
- **风险**: **低**（SPEC 未定义嵌套类；当前行为是静默丢弃而非报错——若 SPEC 定案
  「不支持」应显式拒绝，若定案「支持」则属性缺失）× 修复时注意与 #153
  （空类名崩溃）同文件
- **日期**: 2026-10-09
- **状态**: open

## 现象

```al
class A { class B {} }
print(hasattr(A, "B"))   # false —— B 整个消失，无警告无错误
```

类体内的 `class` 语句既没有被解析为嵌套类（hasattr false、`A.B()` NameError），
也没有报「类体内不允许嵌套类」类错误——语句被静默吞掉。对照：类体内的
`function` 正常成为方法，说明类体语句分发覆盖 function 而（有意或无意地）跳过 class。

## 根因方向

类体解析循环的语句分发未处理 StmtType_Class（或 ParseClassDef 在类体内未被调用），
丢弃无诊断。两个候选定案：
(a) **不支持**：编译错误 "nested class definitions are not supported"（与畸形输入
显式拒绝原则一致，成本低）；(b) **支持**：嵌套类作为类属性挂载（语义决策成本高，
需处理实例化路径 `A.B()`、self 绑定等）。建议 (a) 先行，(b) 留作 SPEC 提案。

## 复现测试用例

`tests/fuzz/test_nested_class_silent_drop.al`（已落盘，RED 守卫：`.expected` 钉
「nested class 拒绝措辞」；当前静默丢弃 rc=0 走 assert(false) 路径，`--only fuzz`
下 FAIL 记账；与 #153（空类名崩溃）同域不同形——本守卫合并入树后两单共用
`tests/fuzz/` 目录互为回归面）。

## 复现

```bash
printf 'class A { class B {} }\nprint(hasattr(A, "B"))\n' > /tmp/nested_cls.al
output/bin/al /tmp/nested_cls.al    # 输出 false，rc=0
```

## 下游影响

从其他语言（Python/Java）迁移的代码期望嵌套类可用；静默丢弃导致后续 `A.B` 引用
报 NameError 时错误位置远离真实病因（定义处无任何提示）。fuzzer 变异（类体插 `class`
关键字）命中该形态即假绿。
