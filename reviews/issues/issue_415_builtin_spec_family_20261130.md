# Issue #415: [vm·低] 内置函数 SPEC 对齐家族（eval 增长/format 截断/repr 失真/fstr unknown/chr 代理/input 边角/map arity 等）

- **分类**: VM 全局内置函数（SPEC 对齐批量）
- **风险**: 低（多数边角；eval 无界增长与 format 截断偏中）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-06 修复合入，P5 批次；逐项处置见文末修复记录，九个守卫转绿；#433 的四张 cancel 窗口守卫失败为预先存在缺陷，与本批无关）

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


## 修复记录（2026-12-06）

1. eval/exec 驻留复用：`EvalOrExec` 缓存从"存深拷贝、每次调用重新追加"改为"首次编译后 codes_ 常驻一次、缓存驻留基址"——循环同源调用不再无界增长 codes_，也不再每次全表重 intern 模块符号；并发同源 eval 用锁内发布去重（后到者丢弃自己的副本）。守卫 test_eval_reuse_loop.al（500 次循环 + 墙钟上界 + 多沙箱求值）。
2. hex/oct/bin/format 结果改为一次性 GcString（`MakeDataString`），不再常驻池化。
3. enumerate 全形态懒化（list 输入也走 IteratorEnumerate 包装，SPEC 承诺的迭代器语义）；start 非整抛 TypeError；map 支持多列表（SPEC `map(fn, *arrs)`，IteratorMap 的多源推进，短源先尽即停）；zip 懒化（新增 IteratorZip 推进分支，逐位置产出合并 list，短源先尽即停）。守卫 test_iter_lazy_semantics.al + test_enumerate_start_type.al。
4. input：前导零行按十进制解析（`0644` → 644，与 int("0644") 对齐）；空行返回空字符串（与 EOF 的 void 哨兵区分）。SPEC zh/en 同步。守卫 test_input_decimal_empty.al。
5. readLine(prompt)：接受字符串提示符并打印（协程协同写出器同款纪律，park 重派不重打）；int 参数（旧的 maxDisplayWidth 死参数）改为 TypeError。两张既有测试按 SPEC 契约更新（旧钉面"忽略 int 参数"为缺陷契约）。守卫：更新后的 test_readLine.al / test_readLine_spec.al 转绿。
6. exit 严格化：非 int（bool/str/float）抛 TypeError（原 float 截断 1.9→1、bool/str 静默变退出码 0）。SPEC zh/en 同步。守卫 test_exit_strict.al。
7. format 浮点格式化改为先量长再渲染（snprintf null 测量 + 精确缓冲），`.100f` 不再在 63 字符截断。守卫 test_format_precision_length.al。
8. repr 浮点与 str 统一为最短往返渲染（新增 `FloatToShortest`，std::to_chars general；原固定 6 位截断使 `repr(1.0000001)=="1"`）。str/fstr/repr 三路共用。SPEC zh/en 同步。守卫 test_repr_float_shortest.al。
9. fstr 渲染补齐缺失槽位类型（function/graph/class/nativeClass/module/void/tensor/ops/intrinsic 按 ToString 同款形式渲染，原一律 `<unknown>`）。
10. chr 拒绝 UTF-16 代理区（0xD800–0xDFFF，原编码为非法 UTF-8 且 ord 回读 65533）。SPEC zh/en 同步。守卫 test_chr_surrogate_reject.al。
11. sorted() 比较器与 list.sort() 统一（新共享头 slot_order.h：类型秩 int<float<string<bool，同型值比较；原 sorted 对非数值类型回落 ToString 字符串比较，与 sort 的混排次序不一致）。守卫 test_sorted_sort_rank_consistency.al。min/max 空序列 ValueError、单参透传、混合升 float、NaN 粘滞、2^53 边界 int 精确比较钉入 test_minmax_edges.al；SPEC min 行补边界说明。

回归：`--only builtin,coroutine --with-suites` 四轮 271/275 绿（唯一红为四张取消窗口守卫 = 预先存在缺陷，独立登记 reviews/issues/issue_433_cancel_window_regex_error_classname_20261206.md，与本批无关）。
