# Issue #284 — [vm/ops] 自引用重赋值 `x = x + y`（目标≡左操作数）对 bytes 抛 TypeError——InstArithAddLocal 缺 bytes 分支

- **分类**: VM 指令 / 融合算术局部指令
- **风险**: **高**（流式缓冲累积的最自然写法 `buf = buf + chunk` 全军覆没；fresh-target
  形式对同一对值却正常——语义分裂且无报错指向性。SPEC 10.8.2 明文 `b1 + b2`
  字节拼接合法）
- **日期**: 2026-11-13
- **状态**: open

## 现象（实测）

| 形式 | SPEC 10.8.2 预期 | 实际行为 |
|---|---|---|
| `c = buf + chunk`（fresh 目标） | bytes 拼接 | ✓ 正常 |
| `buf = buf + chunk`（目标≡左操作数） | bytes 拼接 | **TypeError: unsupported types for binary operation[+]: {\<bytes\>, \<bytes\>}** |
| `buf += chunk`（复合形式） | 同上 | **同 TypeError** |
| `s = s + t`（str 自拼接） | str 拼接 | ✓ 正常（未受累） |
| `"ab" + bytes` | SPEC 明文 TypeError | ✓ 正确报错（另一条消息路径） |

即：同一对 bytes 操作数，仅当赋值目标与左操作数是同一变量时失败。

## 环境

- 命令：`al tests/SPEC/10_string/8_bytes/test_bytes_self_concat.al`
  （release 构建，macOS arm64）
- 复现文件：`tests/SPEC/10_string/8_bytes/test_bytes_self_concat.al`
  （**当前为红**：按 SPEC 行为断言，修复前保持红——本单闭环后转绿）

## 根因

编译器对 `x = x + y` / `x += y`（目标≡左操作数且均为局部变量）发射融合指令
`InstArithAddLocal`（`lang/c/vm/core/ops/fused.cc` "ArithLocal fused instructions"，
直操作 `vars[]` 槽、绕过操作数栈）。该指令的类型分派矩阵：

- int/int、float/int/float 混合 ✓
- string+string、string+其它（混合 +=）✓
- list + 元素/list → 回落栈式 `InstBinaryAdd` ✓
- **bytes+bytes 缺失** → 落入最终 `else` 抛 TypeError（fused.cc:1094 一带）

通用栈式 `InstBinaryAdd`（core/ops/arith_compare.cc）正确支持 bytes+bytes，所以
fresh-target 形式（LoadLocal/LoadLocal/BinaryAdd/StoreLocal）不受影响。两条编译
路径的类型支持矩阵不同步即是病根。

## 修复方向

给 `InstArithAddLocal` 补 bytes+bytes 分支：目标槽直接落地拼接结果
（新 bytes，len = lhs.len + rhs.len；参照 `InstBinaryAdd` 的 bytes 拼接实现，
GcBytesData 追加路径）。附带建议：对照 `InstBinaryAdd` 的支持类型矩阵审查其余
ArithLocal 融合指令（Sub/Mul/Mod 等）与 `InstArithAddLocal` 的差集，避免同类
矩阵漂移再次发生。

## 复现测试

`tests/SPEC/10_string/8_bytes/test_bytes_self_concat.al`（已入套件，修复前红、
修复后绿）：fresh-target 基线、自引用重赋值、复合 `+=`、str 自拼接不回归四组断言。
