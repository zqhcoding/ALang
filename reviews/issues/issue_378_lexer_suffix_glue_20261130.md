# Issue #378: [lexer·高] 数字紧贴冒号后缀胶水：`5:str` 值变字符串、`5:bool` 变 false、`5:list` 远处 TypeError

- **分类**: 词法（字面量类型匹配）
- **风险**: 高（值类型静默改变；错误在远离源码处爆发）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P1 批次）

## 现象

`StartsWithLiteralType` 用 `strstr(literal, "str") == literal` 前缀匹配、无词边界；`:` 紧贴数字即触发。`x = 5:str` → 常量字符串 "5"；`x = 5:bool` → `(value == "true")` 为 false；`x = 5:float` → 5.0；`x = 5:int` → 注解静默消失（空格形式 `5 : int` 正常）；`x = 5:list` → 坏常量在运行时报 "unexpected constant type"。连锁：`{1:intValue}` 重词法为块、三元 `c ? 1 :intVar` 报错、切片 `arr[1:intIdx]` 误导性报错；与 `RejectCallArgAnnotation`（`f(5 : int)` 拒绝）不一致——`f(5:int)` 静默通过。

## 影响

冒号紧贴的合法表达式（三元/切片/注解）被改写为字面量类型匹配。

## 修复方向

胶水判定加词边界（冒号后第一个字符必须是类型名首字母且其后是边界符），或干脆限定 `: int/float/bool/str` 的完整词匹配；不一致形态（call 参数）统一。守卫：五个赋值形态 + 三元/切片/字典键负向矩阵。
