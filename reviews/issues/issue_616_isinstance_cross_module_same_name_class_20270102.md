# issue_616: isinstance 对类对象参数按类名匹配，不同模块的同名类被当作同一个类

- **类别**: 运行时 / 内置函数（`isinstance` 的类对象与类型描述符分支）
- **风险**: 低中（两个模块各自定义同名类时，一个模块的实例对另一个模块的类做 `isinstance` 返回 true，是静默的错误值；
  按类型分支的代码走进错误的分支）
- **日期**: 2027-01-02
- **状态**: open（守卫已写入仓库，修复前判负）

## 现象

模块 A 与模块 B 各定义一个 `class Shape`。A 的 `Shape` 实例对 B 的 `Shape` 做 `isinstance` 返回 true，反过来也一样。
用对方实例的类型描述符做第二参数（`type(b)`）结果相同。两个类的属性与方法互不相同，没有继承关系。

## 复现测试用例

`tests/class/test_class_isinstance_cross_module_same_name.al`；夹具 `tests/class/isinstance_same_name_lib_a.al` 与
`tests/class/isinstance_same_name_lib_b.al`（各定义一个 `Shape`，文件名不以 `test_` 开头）。

```
cd <checkout>
output/bin/al tests/class/test_class_isinstance_cross_module_same_name.al
```

修复前的输出（退出码 1）：

```
[AL3001] tests/class/test_class_isinstance_cross_module_same_name.al:14:8: AssertionError: an instance of the first module's Shape is not an instance of the second module's Shape
    assert(!isinstance(a, isinstance_same_name_lib_b.Shape),
```

## 实测结果

macOS arm64 release 构建，2027-01-02。`pa` 是模块 A 的 `Point` 实例，`pb` 是模块 B 的 `Point` 实例，两个类没有继承关系。

| 调用 | 期望 | 实测 |
|---|---|---|
| `isinstance(pa, A.Point)` | true | true |
| `isinstance(pb, B.Point)` | true | true |
| `isinstance(pa, B.Point)` | false | **true** |
| `isinstance(pb, A.Point)` | false | **true** |
| `isinstance(pa, B.Color)`（不同名） | false | false |

## SPEC 依据

SPEC 内置函数表规定 `isinstance(x, t)` 判断 `x` 是否为 `t` 或其子类的实例；§28.3 规定它按继承链匹配子类。`t` 是另一个
模块里没有继承关系的类时，`x` 不是它的实例。SPEC 没有把不同模块的同名类规定为同一个类。

## 根因方向

`lang/c/vm/core/intrinsics.cc` 的 `isinstance` 实现。类对象分支按类代码下标比较实例的类与查询的类，下标不同时退回
`o->className == codes_[typeCodeIdx].name` 的名字比较，注释写明这条分支服务于没有类代码条目的记录（原生容器、弱引用等
形态只带一个类名字面量），代码没有加这个前提。类型描述符分支（`type(x)` 与内建类型名）只有名字可用，同样按
`o->className == typeName` 判定。

按名字匹配是该提交之前已有的行为；让 `type()` 与 `isinstance` 的类型名查找不再加锁的性能提交保留了这一行为，并补写了
与代码不符的注释。`tests/class/test_isinstance_semantics.al` 锁定了同一模块内的匹配形态，没有覆盖跨模块的同名类。

## 影响

`Point`、`Node`、`Config`、`Error` 这类名字在多个模块里重复出现很常见。用 `isinstance` 做类型分支的代码会把一个模块的
实例当成另一个模块的类型。字典键与集合元素对同名类的判定不在本单范围内。

## 修复方向

类对象分支只在实例没有类代码条目时退回名字比较，其余情况按类代码下标与继承链判定。类型描述符分支需要携带类身份
（例如描述符带上类代码下标），或者明确把按名字匹配记入 SPEC 作为语言规则。

## 验收标准

1. `tests/class/test_class_isinstance_cross_module_same_name.al` 通过，退出码 0。
2. `tests/class/test_isinstance_semantics.al` 继续通过。
3. `tests/class` 类目通过。
