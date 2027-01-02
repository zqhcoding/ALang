# issue_586: 类方法体内的嵌套函数互捕获环未被编译器拒绝

- **类别**: 编译器（lang/c/compiler/stmt_class.cc 的方法体编译循环；RejectNestedCaptureCycles）
- **风险**: 中（不可回收的闭包环被编译通过，每次创建永久保留约 260 字节；是 #487 修复遗漏的发射点）
- **日期**: 2026-12-30
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）

## 现象（macOS arm64，release 构建，树 8bbf8df53）

```al
class Pair {
    function Build() {
        function A() {
            return B
        }
        function B() {
            return A
        }
        return A
    }
}
p = Pair()
a = p.Build()
println(a() != void)
```

编译通过，输出 `true`。普通函数体内的同一形状被编译器拒绝：

```
[AL2001] nested function closures capture each other (A -> B -> A)
```

泄漏实测：循环调用 `p.Build()` 200000 次后，常驻内存为 80832 KB；把两个嵌套函数改为不互相引用的对照版本，同样的
循环为 40864 KB。差值约 40 MB，折合每次创建约 200 字节。

## 根因

`RejectNestedCaptureCycles` 只在 `lang/c/compiler/stmt_assign.cc:1784` 的嵌套函数编译结束处调用。类方法体由
`lang/c/compiler/stmt_class.cc` 第 885-925 行的循环单独编译，绕过了嵌套函数的编译入口，环检测因此没有执行。

## 影响

按 SPEC §6.5，无法释放的闭包环应在编译期拒绝。方法体内的环每次调用方法都会留下一对永不释放的函数对象。

## 复现测试用例

`tests/error/test_class_method_nested_capture_cycle_reject.al` 与同名 `.expected` 文件（当前状态：预期失败，实际
退出码 0 且输出 `true`）。

## 复现命令

```
cd <checkout>
output/bin/al tests/error/test_class_method_nested_capture_cycle_reject.al
```

## 修复方向

方法体编译循环在每个嵌套函数编译结束后调用 `RejectNestedCaptureCycles`，与 `stmt_assign.cc` 的处理一致。

## 验收标准

1. 守卫退出码为 1，错误消息包含环 `(A -> B -> A)`。
2. `tests/error`、`tests/class`、`tests/functions` 聚焦套件通过。
3. `tests/error/test_capture_ring_acceptance.al` 中的合法形状继续编译通过。
