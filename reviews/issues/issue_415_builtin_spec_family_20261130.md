# Issue #415: [vm·低] 内置函数 SPEC 对齐家族（eval 增长/format 截断/repr 失真/fstr unknown/chr 代理/input 边角/map arity 等）

- **分类**: VM 全局内置函数（SPEC 对齐批量）
- **风险**: 低（多数边角；eval 无界增长与 format 截断偏中）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P5 批次）

## 家族清单

1. eval/exec 每调用向 `codes_` 追加新 code 对象并 `InternCodeSymbols(0)` 全表重 intern：循环调用无界增长且越来越慢（无收缩/无复用）。
2. `hex/oct/bin/format` 结果一律 stringPool 常驻池化（无淘汰）：长跑服务按不同值数量慢漏。
3. `enumerate(x, start)` 非整 start 静默 0（SPEC TypeError）；`map` 拒绝双列表（SPEC 记 `map(fn, *arrs)`）；`zip/enumerate` 物化返回 vs SPEC 迭代器（大输入双倍内存）。
4. `input`：前导零按八进制解析（`0644` → 420，与 int() 行为相反）；空行返回 void 与 EOF 不可区分（read-until-void 循环提前停）。
5. `readLine(prompt)` 拒字符串（SPEC 记 prompt 形式）、int 参数被接受但完全忽略。
6. `exit(true)/exit("msg")` 退出码 0（SPEC TypeError）；`exit(1.9)` 截 1；`exit(nan)` UB。
7. `format(1.5, ".100f")` 63 字符静默截断（snprintf）；`format` 未知 spec 静默回落 ToString。
8. `repr` float 固定 6 位（`repr(1.0000001) == "1"`）且与 `str`（最短往返）不一致；自引用见票 #402。
9. `fstr` 对 void/函数/类/内置渲染 `<unknown>`（ToString 有正确名）；REPL 已观察到该症状。
10. `chr(0xD800)`：代理区通过范围检查编码为非法 UTF-8（len 3、ord 回读 65533、strict 解码拒绝自己）。
11. `min/max` 空参/单参、NaN 传播、混排 2^53 边界未钉；`sorted` 与 list.sort 的混排顺序不一致（ToString 比较 vs 类型秩）。

## 修复方向

eval code 复用/收缩策略；池化加淘汰或放弃池化；逐项按 SPEC 修正（input 八进制改十进制、空行 ""、readLine prompt、exit 严格化、format 长度、repr 最短往返、fstr 全类型、chr 拒代理区）；map/enumerate/zip 按 SPEC 实现。守卫：逐项（eval 循环 RSS 稳定、format 长度、repr 一致性、chr 代理负向、input 矩阵）。
