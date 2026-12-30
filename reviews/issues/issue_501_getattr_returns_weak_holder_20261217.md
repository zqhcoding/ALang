# Issue #501: [语言运行时/低] getattr 与 vars 读 weak 属性返回内部持有者

- **分类**: 语言运行时（VM / 属性读取；弱引用机制正确性）。
- **风险**: 低。点号读取路径行为正确，仅反射入口出错。
- **日期**: 2026-12-17
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-17 开发方修复，待审计方验收。修复记录见 `reviews/issues/tofix_issue_501.md`）

## 现象（实测）

macOS arm64 Release。声明 `weak t` 的类，`o.t = lst`（lst 由局部变量强持有）后：

- `getattr(o, "t")` 返回 `<object:weakref>`，应为目标值 `[1, 2]`；
- `vars(o)` 的 `t` 键同样是 `<object:weakref>`；
- 点号读 `o.t` 正确返回目标，强引用丢弃后正确返回 `void`。

代码证据：`VM::FindObjectAttr`（`lang/c/vm/core/ops/call.cc:787-791`）对属性槽原样拷贝，不经过
`WeakAttrUnwrap`；写入侧 `SetObjectAttr`（`call.cc:824-829`）会包装，读写不对称。

## 影响

- 反射入口拿到的是内部持有者对象，把它当目标值用的程序行为错误。
- 规范中"原生 GetAttr 不解包 weak 字段"的表述与本次修复方向需要一并对齐。

## 修复方向

`FindObjectAttr` 及 `getattr`、`vars`、原生 `GetAttr` 的全部取值点在返回前过一次 `WeakAttrUnwrap`，
与点号读取路径一致；规范表述同步修订。

## 复现

```al
class H {
  weak t
}
o = H()
lst = [1, 2]
o.t = lst
<: str(getattr(o, "t")) + "\n"   # <object:weakref>，应为 [1, 2]
<: str(vars(o)) + "\n"           # t 键为 <object:weakref>
```
