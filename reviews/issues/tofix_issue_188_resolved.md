# tofix_issue_188: .alc 缓存命中释放模块常量池（ConvertConstType use-after-free）（red 方处置）

- **状态**: tofix（待审计方验收）
- **处置日期**: 2026-10-16
- **根因（代码级定位）**: `VM::StabilizeConstants`（import.cc）只把 str/fstr 常量
  回填进 VM 驻留池；`ConstType_bytes` 载荷仍指向 (a) `LoadAlcBytecode` 局部
  `vector<Code>` 的 StableVector 块（函数尾销毁）或 (b) 新编译路径 moduleCompiler
  的 Code 字符串池（作用域尾死亡）。运行期读者：`InstLoadConst` bytes 分支与
  `ConvertConstType` bytes 分支（strLen==0 时 strlen 回退，与下游 strlen(3)
  ASan 栈精确吻合；下游 20261015T115403Z 转储经符号化即
  `ConvertConstType ← InstNewObject`，正是本缺陷现场）。
- **连带缺陷（同批修复）**: 类属性默认值的编译器 `default:` 分支（bytes 字面量）
  从未记录 `cons.strLen`。含 NUL 的 bytes 默认值即使全新编译，也会在首次转换时被
  strlen 截断（实测 `b"pk\x00\x03"` len=2）；三处继承常量跨代码复制点只对
  str/fstr 重新驻留，bytes 指针遗留在父模块已释放的池中。
- **修复（`2e98a3a6`）**: VM 侧 StabilizeConstants 补 bytes 长度感知回填
  （intern 池 + strLen 刷新 + ConstAuditAdd）；编译器记录 strLen 并在三处
  跨代码复制点对 bytes 重新驻留。
- **验证**: 扩展守卫 `tests/cache/test_string_const_cache_uaf.al`（空 bytes +
  NUL 嵌入 bytes 默认值 + 方法体 bytes 字面量）。修复前下游 ASan 二进制
  缓存轮 UAF（`InstLoadConst`，rc=134），修复后 fresh+cache 双轮干净（自有
  ASan 构建）；`--double` 两轮约定覆盖；聚焦回归 cache/class/lexer/parser
  109/109 ×2（ASan）；全量套件三轮含 cache 套件全部通过。
- 备注：建档时与 gc temp-roots 工单撞号 #186，已按协议重编号为 #188。
