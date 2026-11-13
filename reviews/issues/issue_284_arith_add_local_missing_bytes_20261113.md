# Issue #284 — [vm/ops·resolved] 自引用重赋值 `x = x + y`（目标≡左操作数）对 bytes 抛 TypeError——InstArithAddLocal 缺 bytes 分支

- **分类**: VM 指令 / 融合算术局部指令
- **风险**: **高**（流式缓冲累积的最自然写法 `buf = buf + chunk` 全军覆没；fresh-target
  形式对同一对值却正常——语义分裂且无报错指向性。SPEC 10.8.2 明文 `b1 + b2`
  字节拼接合法）
- **日期**: 2026-11-13
- **状态**: resolved（2026-11-13 红方修复 `0521132b`：slice 热路径 + fused.cc 双
  分发副本补 bytes+bytes 拼接分支、IncLocal 补 bytes 字面量分支、list 追加接受
  bytes 常量元素、eval 语境混合 str 加法对齐栈式/SPEC 语义；矩阵差集审计详见
  `tofix_issue_284_resolved.md`）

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

## 修复记录（2026-11-13，`0521132b`）

矩阵差集审计把修复面从单条指令扩到同族三处 + 一处语义对齐（完整清单与验证
数据见 `tofix_issue_284_resolved.md`）：

1. `InstArithAddLocal`（fused.cc，次级分发副本）：补 bytes+bytes 分支；
2. `do_hot_ArithAddLocal`（slice.cc，**主解释器热路径**，票据实测命中点）：
   补 bytes+bytes 分支；
3. `InstIncLocal`（常量复合赋值族）：补 `buf += b"..."`（bytes 字面量 RHS）
   分支 + list 追加路径接受 bytes 常量元素（栈式 `lst += b"xy"` 本就合法）；
4. eval 语境 `InstArithAddLocal` 的混合 str+非 str 分支由「拼接」对齐为
   TypeError（SPEC §4.2/§4.6.1：`+=` 即 `+` 的糖，无隐式拼接；主路径与栈式
   路径本就拒绝）。

守卫同文件扩四组断言（const-RHS、list+bytes、eval 语境自加/混合拒绝、
JIT 热循环侧退出等价）。
