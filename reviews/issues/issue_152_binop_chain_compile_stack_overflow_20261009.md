# Issue #152 — [compiler/高] 二元运算链编译期递归爆栈：16000 项 `1+1+...` SIGSEGV（eval() 可达，DoS 向量）

- **分类**: 编译器健壮性（表达式编译递归 × 栈深度防护缺口）
- **风险**: **高**（进程 SIGSEGV；`eval()` 可达 → 远程 DoS 向量；解析防护 AL_PARSE_DEPTH 只保 parser 不保 compiler）
- **日期**: 2026-10-09
- **状态**: resolved（2026-10-10 蓝军验收通过：修复 `09c74167` AL_COMPILE_DEPTH 限深守卫转绿 + 全量套件绿；原 open 系状态行未同步）

## 现象

左结合二元运算链（如 `x = 1+1+1+...`）项数超过约 8k–16k 时，编译阶段 SIGSEGV：

| 链长（`1+`项数） | 实测 |
|---|---|
| 1000 | ✓ rc=0，输出 1000 |
| 8000 | ✓ rc=0，输出 8000 |
| 16000 | **SIGSEGV（rc=139）** |
| 32000 | **SIGSEGV（rc=139）** |
| 50000 | **SIGSEGV（rc=139）** |

且 `eval()` 同样可达：运行时拼接 20000 项链传入 `eval()`，解释执行中 SIGSEGV ——
不依赖磁盘源文件，任何接受动态字符串做 eval 的宿主（REPL、模板、配置）都可被打崩。

## 复现测试用例

`tests/fuzz/test_binop_chain_eval_crash.al`（已落盘，RED 守卫：`.expected` 钉终态
「编译期资源限制报错 + exit 1」；当前 rc=139 SIGSEGV，`--only fuzz` 下 FAIL 记账）。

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

`CompileBinary`（lang/c/compiler/compiler.cc:5755 附近）对左结合链生成左深 AST 后按
`CallExprHandler(expr->expr.Binary.left)` **无深度计数的同步递归**下钻——每层一个 C++ 栈帧，
16000 层击穿默认 8MB 线程栈。既有 `AL_PARSE_DEPTH=1000`（issue #11 引入）只保护 parser
的 ParseExpr/ParseStmt 递归；二元链由**循环**而非递归解析（token 流平铺），AST 深度对
parser 不可见，编译期遍历成为新的无防护递归面。对照：deep_block（16000 层 `{}` 嵌套）
被 parser 防护正确拒绝（"nesting too deep"），证明防护只差 compiler 这一侧。

## 期望

编译器表达式遍历加与 parser 一致的深度防护（超限报 "expression too deeply nested" 类
编译错误），或将 CompileBinary 左链下钻改为显式栈迭代。防御底线：任何用户输入（含
eval）不应能击穿进程——错误退出而非崩溃。

## 下游影响

接受外部脚本/表达式做 eval 的宿主进程可被一条 ~50KB 的字符串远程打崩（SIGSEGV 无
诊断输出）；超长算式即使合法来源（代码生成器、数学表达式引擎）也会崩溃而非报错。
