# issue_585: 单参数自递归的直接调用指令在帧复用路径上不关闭开上值，闭包跨帧读到 0

- **类别**: 编译器 / VM（lang/c/vm/core/ops/call.cc 的 InstCallDirectLocalConstSub；lang/c/compiler/expr_call.cc）
- **风险**: 中（闭包读到错误值且无任何报错；是 #573 修复遗漏的兄弟路径）
- **日期**: 2026-12-30
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）

## 现象（macOS arm64，release 构建，树 8bbf8df53）

```al
function V(n) {
    captured = n * 100
    f = function() { return captured }
    before = f()
    if n == 0 {
        return [before, -1]
    }
    inner = V(n - 1)
    after = f()
    return [before, after, inner]
}
r = V(2)
println(r[0], r[1], r[2])
```

输出 `200 0 [100, 0, [0, -1]]`。同一闭包在递归调用前返回 200，递归返回后返回 0；内层同样如此。把调用写成
`V(n - 1 - 0)`（编译为普通 `CallDirect`）后输出 `200 200 [100, 100, [0, -1]]`。`ALANG_NO_COLLECTORS=1` 下结果相同。

## 根因

编译器把单参数 `name(n - const)` 形式的自递归调用编译为 `InstCallDirectLocalConstSub`
（`lang/c/compiler/expr_call.cc`）。该指令在 `lang/c/vm/core/ops/call.cc:1519` 起有一条与 `InstCallDirect` 平行的帧
复用分支，#573 的修复（`91a164d0b`）只在 `InstCallDirect` 的调用前与 `InstReturnVal` 的返回路径上关闭开上值，没有
触及这条分支。帧被下一层递归复用后，上一层闭包的开放上值指向了新帧的槽。

## 影响

闭包与单参数自递归组合时读到错误值，结果取决于递归深度。

## 复现测试用例

`tests/functions/test_closure_capture_direct_sub_recursion.al`（当前状态：预期失败，rc=1，断言消息
"the closure reads its own frame after the recursive call: 0"）。

## 复现命令

```
cd <checkout>
output/bin/al tests/functions/test_closure_capture_direct_sub_recursion.al
```

## 修复方向

`InstCallDirectLocalConstSub` 的帧复用分支在复用前关闭当前帧的开上值，与 `InstCallDirect` 的处理一致；
`fused.cc` 中 fused 返回路径（第 854 行与第 914 行附近）与 `InstReturnVal` 的对应分支补齐同样的处理。

## 验收标准

1. 守卫通过。
2. `tests/functions`、`tests/coroutine`、`tests/jit` 聚焦套件通过。
3. JIT 开启与 `-j=disable` 下守卫结果一致。
