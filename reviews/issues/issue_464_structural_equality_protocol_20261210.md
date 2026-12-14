# Issue 464: [语言语法/高] 对象/容器无结构相等途径

- **分类**: 语言语法（相等语义）。A 类真离群：`==` 恒指针同一性，且无任何第二条相等通道。
- **风险**: 高。用户类与容器没有可定义相等的方式；集合/字典语义受限。
- **日期**: 2026-12-10
- **状态**: open

## 现状

SPEC §4.2/§9.7：对象/容器 `==` 恒指针比较；无 `is` 运算符、无 equals/hashCode 覆写协议、无运算符重载。测试普遍手写 ListEq 逐元素辅助函数。主流：Java equals()/hashCode()、Kotlin ==(equals)、Swift Equatable、Rust PartialEq、Python __eq__。

## 修复方向

双下划线钩子（`__equals(other)` / `__hash()`，与既有 `__finalize` 同族）或协议式方案；容器 `==` 改结构相等或提供显式 listEquals 内建。

## 验收建议

`tests/class/` 契约测试：自定义相等、hash 一致性、dict 键行为、unique/dict 键族联动。SPEC §4.2/§7/§9 同步。
