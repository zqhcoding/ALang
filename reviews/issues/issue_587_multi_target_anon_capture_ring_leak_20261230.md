# issue_587: 多赋值目标持有的匿名自引用环泄漏

- **类别**: 编译器（lang/c/compiler/stmt_assign.cc 的匿名持有者登记）
- **风险**: 中（每次创建保留约 130 字节；是 #524 修复遗漏的赋值形态）
- **日期**: 2026-12-30
- **状态**: tofix（2027-01-02 审计方验收不通过，维持 tofix）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）

## 现象（macOS arm64，release 构建，树 8bbf8df53）

```al
function MakeSelfRef() {
    a, b = [function() { return a }, 1]
    return a
}
```

守卫以 40000 次创建为一轮，共运行 8 轮，常驻内存没有一轮与上一轮相同：

```
AssertionError: multi-target anonymous self-reference rings retain process memory:
the footprint never repeats (72080 KB)
```

单目标形式 `a = function() { return a }` 由 `tests/error/test_anon_capture_ring_leak_free.al` 覆盖并通过。

## 根因

匿名持有者名字在 `lang/c/compiler/stmt_assign.cc:162-165` 仅当赋值语句的目标是单个名字时登记。多赋值语句
（`a, b = ...`）是另一条语句类型，不经过该分支，持有者名字没有登记进环处理。

## 影响

通过多赋值创建的匿名自引用闭包每次创建永久保留约 130 字节。

## 复现测试用例

`tests/error/test_anon_capture_ring_multi_target_leak_free.al`（当前状态：预期失败，rc=1）。

## 复现命令

```
cd <checkout>
output/bin/al tests/error/test_anon_capture_ring_multi_target_leak_free.al
```

## 修复方向

多赋值语句对每个是名字的目标执行与单目标赋值相同的匿名持有者登记。

## 验收标准

1. 守卫通过（常驻内存在 8 轮内出现重复）。
2. `tests/error` 聚焦套件通过。
