# Issue #152 — [compiler/高] 二元运算链在编译期递归导致栈溢出：16000 项 `1+1+...` SIGSEGV（eval() 可达，构成 DoS 攻击面）

- **分类**: 编译器健壮性问题。表达式编译是递归实现，且缺少栈深度防护
- **风险**: 高。进程 SIGSEGV；`eval()` 路径同样可达，构成远程 DoS 向量。现有 AL_PARSE_DEPTH 防护只保护 parser，不保护 compiler
- **日期**: 2026-10-09
- **状态**: resolved。2026-10-10 蓝军验收通过：修复 `09c74167`，增加 AL_COMPILE_DEPTH 限深守卫后守卫测试转绿，全量套件绿。此前状态行仍显示 open，未同步

## 现象

左结合二元运算链（如 `x = 1+1+1+...`）项数超过约 8k–16k 时，编译阶段 SIGSEGV：

| 链长（`1+`项数） | 实测 |
|---|---|
| 1000 | ✓ rc=0，输出 1000 |
| 8000 | ✓ rc=0，输出 8000 |
| 16000 | SIGSEGV（rc=139） |
| 32000 | SIGSEGV（rc=139） |
| 50000 | SIGSEGV（rc=139） |

`eval()` 同样可达：在运行时拼接一条 20000 项的链传入 `eval()`，解释执行过程中
SIGSEGV。这条路径不依赖磁盘源文件，任何接受动态字符串做 eval 的宿主
（REPL、模板、配置）都会因此崩溃。

## 复现测试用例

`tests/fuzz/test_binop_chain_eval_crash.al`（测试文件已随仓库提交，作为 RED 守卫：
`.expected` 固定的终态是「编译期资源限制报错 + exit 1」；当前实际 rc=139 SIGSEGV，
在 `--only fuzz` 下计入 FAIL）。

## 复现

```bash
# 磁盘源文件形态（16k 项）
printf 'x = %s\nprint(x)\n' "$(python3 -c "print('+'.join(['1']*16000))")" > /tmp/chain.al
output/bin/al /tmp/chain.al          # SIGSEGV rc=139

# eval() 动态构造形态（DoS 向量，无需预置源文件）
cat > /tmp/chain_eval.al <<'EOF'
function BuildChain() {
    s = "x = 1"
    for i : range(20000) { s = s + "+1" }
    return s
}
print("eval start")
eval(BuildChain())
print("eval survived")
EOF
output/bin/al /tmp/chain_eval.al     # 打印 "eval start" 后 SIGSEGV
```

## 根因方向

`CompileBinary`（lang/c/compiler/compiler.cc:5755 附近）对左结合链生成左深 AST 后，
按 `CallExprHandler(expr->expr.Binary.left)` 同步递归下钻，且不计数深度。
每层递归占用一个 C++ 栈帧，16000 层耗尽默认的 8MB 线程栈。
既有的 `AL_PARSE_DEPTH=1000`（issue #11 引入）只保护 parser 的 ParseExpr/ParseStmt
递归；二元链由循环而非递归解析（token 流平铺展开），parser 看不到 AST 的深度，
于是编译期遍历成了一条不受深度防护约束的新递归路径。
对照：deep_block（16000 层 `{}` 嵌套）被 parser 防护正确拒绝
（报 "nesting too deep"），说明防护体系缺的只是 compiler 这一侧。

## 期望

给编译器表达式遍历加上与 parser 一致深度限制，超限时报
"expression too deeply nested" 这类编译错误；或者把 CompileBinary 的左链下钻
改成显式栈迭代。防御底线：任何用户输入（包括 eval 的内容）都不应击穿进程，
遇到超限应报错退出，而不是崩溃。

## 下游影响

接受外部脚本或表达式做 eval 的宿主进程，可以被一条 ~50KB 的字符串远程打崩
（SIGSEGV，且没有诊断输出）；超长算式即使来源合法（代码生成器、数学表达式引擎），
也表现为崩溃而不是报错。
