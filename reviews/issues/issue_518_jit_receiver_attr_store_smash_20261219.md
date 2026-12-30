# Issue #518: [jit·致命] 编译后的 this 接收者属性存储污染接收者槽位：整型值假 TypeError 退出、浮点值 SIGSEGV

- 类别：JIT 正确性
- 风险：致命（常见写法 `self.attr = 算术表达式` 在热循环内触发；轻则进程 exit 1，重则 SIGSEGV）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-19 开发方修复完成，待审计方验收；修复记录见 `reviews/issues/tofix_issue_518.md`）

## 现象（实测，macOS arm64 release，同一程序双模式对照）

```al
class Holder {
    w = 1
    function Fill(n) {
        i = 0
        while i < n {
            self.w = i + 7
            i += 1
        }
        return self.w
    }
}
h = Holder()
println("result=" + str(h.Fill(4000)))
```

- 解释器（`--jit=disable`）：`result=4006`，rc=0。
- JIT（默认）：`TypeError: expected object slot for StoreAttr, got: float`，rc=1。
- 触发边界精确：`n=1022` 双模式 PASS，`n=1023` FAIL（热阈值后 trace 编译、guard-exit 恢复即坏）。

浮点属性同形状（`self.w = self.w + 1.0`）：

- 解释器：`r=4001.5`，rc=0。
- JIT：SIGSEGV，rc=139，fault addr 0x1，回溯两帧落在无符号 JIT 代码区。

## 平台矩阵（审计方三平台守卫复跑，2026-12-19）

| 平台 | 整型值形状 | 浮点值形状 |
|---|---|---|
| macOS arm64（clang） | 假 TypeError，rc=1 | SIGSEGV rc=139 |
| Linux x86_64（gcc） | SIGSEGV rc=139 | SIGSEGV rc=139 |
| Windows x64（MSVC） | PASS（不触发） | PASS（不触发） |

MSVC 构建不触发（代码生成差异），gcc 构建双形状全部 SIGSEGV。

## 形状规律（已系统枚举）

值来自融合算术节点（`i + 7`、`self.w + 1.0`、`t + 0.5`、常量 `2.0`）喂给 this 接收者 store 时必坏；`self.w = i`（纯局部值）不坏；非 this 局部接收者（`o.w = i + 3`）在录制期 abort 安全回退不坏。与 #367 当年 JitNewObject 结果未掩码同类：值位型别（kTagFloat/kTagInt）进了对象槽位。

## 复现测试用例

`tests/jit/test_jit_receiver_attr_store.al`（守卫已写入仓库，当前 RED：整型臂报假 TypeError）。

## SPEC 引用

§22.6（JIT 与解释器语义一致性）；§7.1（属性赋值）。

## 源码证据

`lang/c/jit/trace_recorder.cc` 的 IR_STORE_ATTR 发射与 `jit_runtime.cc` 的 `JitStoreAttr*` 恢复路径：guard-exit 后重放 store 时接收者槽位携带融合算术节点的值型标签，未按对象操作数装载（对比 #422/#424 的 StageObjectArg 剥标签纪律）。

## 影响

热循环中更新实例属性的常见写法在 JIT 下静默错值（假 TypeError 直接终止程序）或崩溃；守卫盲区同 #489（常量下标/单对象形态守卫缺失）。

## 修复方向

store-attr 的对象操作数装载点统一经 StageObjectArg 剥 kPtrMask（对齐 #424 的 x86 修复纪律）；恢复路径对融合算术来源的操作数按 tag 判定回退解释器。修复后守卫转绿，并补 `n=1023` 边界断言。
