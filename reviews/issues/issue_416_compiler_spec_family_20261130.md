# Issue #416: [compiler·低] 编译器/注解对齐家族（返回注解浅查/推断不对称/kw 聚合默认值/注解信任面/24 位索引/池去重/重复键/模块级 return）

- **分类**: 编译器（契约与诊断）
- **风险**: 低（宽松接受或诊断缺失；#3 偏中：kw 形式比位置形式少能力）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-06 修复合入，P5 批次；逐项处置见文末修复记录，七个守卫转绿）

## 家族清单

1. 返回注解 `: list/: set/: dict` 只比 SlotType（容器映射 Object）：返回类实例静默通过（参数注解检查容器 data 指针，两路不一致）。
2. 注解推断不对称：`x : float = -5`、`x : int = 1 + 2` 走 Unknown 跳过校验，字面量形式则严格双向拒绝（SPEC：两种方向都严）。
3. kw 调用的默认值静态识别只认标量：`function f(a, b = [1,2], c = 5)` 位置形式 `f(1)` 通过、kw 形式 `f(1, c=9)` 编译错"missing required argument b"；`a = void` 默认同型。
4. 注解信任面（票 #370 的编译侧根源）：普通重赋值/分支赋值不校验注解（`a : int = 8; a = a / 2` 静默变 float）——修 #370 的运行时检查后，此处决定是否补静态校验对齐"每条赋值路径受注解约束"。
5. `CallMethodImm` 方法名常量索引打包 24 位无编译期守卫（常量池超 2^24 静默改名）；`DoCallKw` kwPairCount ≥ 2^20 溢入 posCount。
6. `FindConstantIndex` 无法去重 0b/0o 字面量（strtoll base 0 提前停）：重复入池（体积膨胀，值正确）。
7. dict 字面量重复键不诊断（运行期后者覆盖；SPEC 未定论——定论后对齐）；模块级 return 编译不拒（运行期行为已由票 #372 覆盖融合路径，非融合路径置停机）。
8. 多赋值带注解目标历史缺口已由 #27 系列修复；`test_annot_reassign_bypass.al` 缺 .expected 的守卫账目不一致（顺带修复）。

## 修复方向

返回注解走参数注解同款检查；推断覆盖 Unary/混合二元；kw 默认值识别对齐 BuildConstDefaultTree；#4 按 #370 修复方案决定静态/运行时分工；索引打包加守卫；0b/0o 去重；#7 按 SPEC 定论。守卫：逐项。

## 修复记录（2026-12-06）

1. 返回注解严格化：三处运行时检查点（`InstReturnVal` 慢路径 + 两处融合返回路径）从裸槽位标签比较改为复用参数路径的 `ValidateElementValue`——容器按实际容器对象判定（list/set/dict 的 data 指针），类实例不再满足容器注解；返回注解无元素参数，仅查基类型。SPEC §3.3.5 zh/en 补「检查与参数注解同款严格性」。守卫 test_ret_annot_container_strict.al（类实例对 `: list` 报 TypeError）+ test_ret_annot_container_ok.al（真容器通过、void 注解不约束）。
2. 推断覆盖 Unary/数值二元：`InferTypeFromExpr` 补 Unary（一元负号保数值类型、not/! 产 bool、~ 保 int/list）与 Binary 全算术/比较面（比较与逻辑产 bool、移位/位运算保 int、加减乘 int×int→int 含 float→float、除法恒 float 对齐 §4.1.4、取模同形、`+` 保字符串拼接与 list 拼接、双 List 相加产 List）；双操作数任一 Unknown 仍保守跳过。守卫 test_annot_infer_unary_strict.al（`x : float = -5` 编译错）+ test_annot_infer_numeric_ok.al（`x : int = 1 + 2`、除法浮点注解等六形态）。
3. kw 调用默认值识别对齐运行时 `HasArgDefault`：聚合默认值（list/set/dict 常量树）与 void 字面量默认值不再落入"missing required argument"；`InstLoadConst` 补容器聚合分支（每次加载构建新容器，保持可变默认值不跨调别名的契约）。守卫 test_kw_call_aggregate_default.al（kw/位置/混合三形态 + void 默认 + 每调用独立容器）。
4. 注解信任面：静态侧由第 2 项推断扩展闭合——`a : int = 8; a = a / 2`（普通重赋值 + 推断 Unknown 的组合缺口）现编译报 "expected 'int' but inferred 'float'"（实测）；分支/多赋值路径沿用既有 ValidateTypeAnnotation 接线（#27 系列）；融合算子的运行时信任面由 #370 的运行时检查覆盖，静态/运行时分工定论为「静态查推断可得的表达式，运行时查融合与跨边界值」。
5. `CallMethodImm` 方法名常量索引加编译期守卫（7 处 24 位打包点）、全部关键字调用 20 位字段打包点加 `GuardKwCallFieldWidth`（12 处）、`ImportModule` 聚合对数加 20 位守卫——超限即编译错，不再静默改写邻接字段。运行期守卫不可行（需 2^24 常量池），以编译期拒绝 + 读码复核为准。
6. `FindConstantIndex` 的 int 分支改为前缀感知解析（0b/0o/0x 显式基，镜像 ParseIntLiteralOrDie），0b/0o 字面量现可去重，池不再重复膨胀。池体积无外部可观测面，以读码复核为准。
7. dict 字面量重复常量键编译拒绝（按解析值判定，`0b1` 与 `1` 同键；fstr/非常量键保持运行期后值覆盖）；模块顶层 return 编译拒绝（原非融合路径运行期静默停机）。SPEC §11.1 zh/en 补重复键条款、§13.1 zh/en 补顶层 return 禁用条款。守卫 test_dict_dup_key_reject.al + test_module_return_reject.al。
8. 甄别：多赋值带注解目标由 #27 系列覆盖；`test_annot_reassign_bypass.al` 的 .expected 已存在（#417 批次核实），无待办。

回归：`--only type_annot,functions,module,dict --with-suites` 三轮全绿（202/168/167）；全量增量构建通过（stdlib 与 SPEC 套件在推断严格化下零失败）。
