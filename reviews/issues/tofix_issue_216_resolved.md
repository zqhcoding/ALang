# tofix_issue_216 — 函数默认参值支持容器字面量（list/set/dict）与 void

- **状态**: tofix（红方实现落树待验收）
- **登记日期**: 2026-10-27
- **类别**: 能力演进（非缺陷）；语义定案 = **逐调用新值**（与属性初始化器先例同构，
  规避 Python 共享可变默认值陷阱）

## 实现

1. **常量体系**（compiler.h）：`Constant` 增 `std::shared_ptr<ConstantAggregate>`
   聚合载荷（kind + 嵌套 items；dict 展平为 key/value 对）——树在编译后不可变，
   跨 Code 拷贝共享（shared_ptr），`.alc` 序列化按 kind 递归读写（kCacheVersion
   保持 1，项目未发布版本无兼容性约束）。
2. **编译器**（stmt_assign.cc `BuildConstDefaultTree`）：参数默认值接受
   list/set/dict 字面量（元素仅标量字面量 int/float/bool/str/fstr；dict 键与
   set 元素限可哈希标量）与 `= void`；非常量表达式（调用/变量/负数字面量）以
   指引性错误拒绝（保留 `invalid function parameters` 前缀，既有两枚 .expected
   钉测子串匹配不变）。
3. **运行时**（class_ops.cc `ConvertConstAggregate`）：每次默认填充从聚合树
   构造**全新**容器（与 list/set/dict intrinsics 相同的 GcRef+TempRootGuard
   纪律）——逐调用新值语义由此自然成立；`HasArgDefault` 扩展 void 与聚合形态。
4. **生命周期两段固定**：
   - `Compiler::StabilizeModuleCodes`（module_import.cc）补聚合递归
     （`StabilizeAggregateStrings`）：缓存加载的嵌套 str 指针从反序列化临时池
     复制进 Code 自有 StableVector——**否则悬垂**（该缺陷在调试期实测为
     fprintf 时序翻转的 UAF 形态：加载期临时池死亡后按堆复用状态读出空串，
     4/4 稳定复现 len 1/false → 修复后 4 轮 fresh+cache 全对）；
   - `VM::StabilizeConstants`（import.cc）补 `StabilizeAggregate` 递归：重指向
     VM interned 池（编译器原始池随 Compiler 死亡；幂等——树共享多 Code 副本
     重复稳定无害，ConstAuditAdd 为集合语义）。
5. **序列化**（bytecode_cache.cc）：Serialize/DeserializeConstant 聚合分支
   （空容器也物化 agg——HasArgDefault 以 agg 非空为准）+ BuildStringPool 补
   `collectAggregate` 收集嵌套串（嵌套串不在池索引时保存侧 GetStringIndex
   填 0，加载侧解析为空串——实测复现）。

## SPEC 同步

§6.2.1：支持类型表增 list/dict/set 字面量与 void；新条款"容器默认值语义
（逐调用新值）"；限制节更新（非常量表达式拒绝指引、`= void` 使省略与显式传
void 不可区分）。

## 测试（与实现同提交）

- `tests/functions/test_default_container_literals.al`：验收点 1-5 + void 默认
  值 + 空容器字面量 + 既有哨兵模式回归（单内验收建议全数覆盖）+ fresh/cache
  双跑。
- `tests/functions/test_default_container_reject.al` + `.expected`：调用表达式
  默认值编译期拒绝钉测（新指引消息）。
- `tests/SPEC/6_functions/2_parameters/2_container_default/`：SPEC 镜像
  （逐调用新值 + 覆盖 + 嵌套 + void）。
- 既有钉测：test_expr_default_reject / test_neg_literal_default 维持 PASS
  （子串匹配）。

## 验证（本地）

- 聚焦套件 `--only functions,dict,set --double` 全绿（含缓存往返轮）。
- 手工探针（含嵌套/void/空容器/哨兵）fresh+cache 各 4 轮稳定全对。
- 全量套件门禁 + benchmark 随批次门禁记录（进行中/见批次报告）。
