# Issue #153 — [parser/高] `class { }` 空类名直接 SIGSEGV（ParseIdentifier nullptr 未检查）

- **分类**: 解析器健壮性（类定义语句 × 空名崩溃）
- **风险**: 高（进程 SIGSEGV；畸形输入一段就能打崩，是 fuzzer 优先捕获的对象）
- **日期**: 2026-10-09
- **状态**: resolved（2026-10-10 蓝军验收通过。修复 `5f27edba` 对该输入带位置拒绝报错后转绿，全量套件绿；此前状态为 open 是因为状态行未同步）

## 现象

`class` 关键字后缺少类名（直接接 `{`）时进程 SIGSEGV（rc=139），无任何错误诊断：

```bash
$ printf 'class { }\nprint("survived")\n' > /tmp/anon_class.al
$ output/bin/al /tmp/anon_class.al
# [CRASH] ========== TERMINATE ==========
# why: SIGSEGV
```

对照：同语法的函数形态 `function() { }` 被正常解析为匿名函数字面量（合法表达式），
说明「缺省名」在语言其他位置有先例，唯独 class 路径崩溃。

## 根因方向

`ParseClassDef`（lang/c/parser/parser.cc:1497 附近）对类名位置调用 `ParseIdentifier()`，
其返回 nullptr（`{` 不匹配标识符模式）后，没有做任何空指针检查就传给 `MakeClassStmt`；
`MakeClassStmt`（lang/c/parser/stmt.h:765）第一行解引用 `id->lineStart`，造成空指针崩溃。
修复方向二选一：
(a) 匿名类合法化：缺名时跳过名称解析并生成无名类（需 SPEC 决策语义）；
(b) 编译错误：`ParseIdentifier()` 返回空时报 "expected class name after 'class'" 类
带位置诊断的错误。fuzzer 发现的其他畸形输入（`0x`、`1 += 2`）只是报错，本单是崩溃，
最低要求是优雅报错。

## 期望

不崩溃。SPEC §7 未定义匿名类，当前合理解为 (b) 编译错误 + 位置诊断。

## 复现测试用例

`tests/fuzz/test_class_anon_name_parse_segv.al`（已保存在仓库中，RED 守卫：`.expected`
固定要求「带位置编译错误 + exit 1」；当前 rc=139 SIGSEGV，在 `--only fuzz` 下计为失败）。

## 复现

```bash
printf 'class { }\n' > /tmp/anon_class.al && output/bin/al /tmp/anon_class.al   # SIGSEGV
printf 'class 1x { }\n' > /tmp/badname_class.al && output/bin/al /tmp/badname_class.al  # 对照
```
