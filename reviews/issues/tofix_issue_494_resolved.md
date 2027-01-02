# tofix_issue_494 — 解析器 AST 池退出顺序 use-after-free（#494）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-17 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_494_parser_pool_exit_order_uaf_20261217.md`

## 根因

AST 池改为 thread_local（并发编译修复的一部分）之后，主线程的 thread_local 对象析构与
静态 `AstPoolCleaner` 的析构在退出时的先后顺序由平台运行时决定：glibc 的退出序列先跑
vector 自身析构（释放节点指针数组缓冲），再跑静态清理器的析构——后者再遍历同一个池，
读到已释放缓冲并在其后的 free 上触发无效指针 abort。正常路径每个解析结束都会清空池，
只有"致命路径退出时池里仍留有节点"的用例命中；macOS 退出序列顺序相反，同样的代码不崩。

## 修复内容

池的节点释放收归池对象自身：`ExprNodePool`/`StmtNodePool` 两个 thread_local 包装结构，
析构函数先释放全部节点、再由成员 vector 释放自己的缓冲——顺序由类型自身保证，不再依赖
任何跨对象清理顺序。静态 `AstPoolCleaner` 删除。附带收益：worker 线程退出时其线程本地
池的节点此前无人释放，现在随线程退出自动释放。`ClearExprPool`/`ClearStmtPool` 公共入口
语义不变。

## 守卫

六个拒绝用例（`tests/error/test_nested_capture_chain_cycle.al` 等）的退出码语义。

## 验证记录（2026-12-17）

- Linux x86_64 ASan 构建：六个拒绝用例全部恢复预期退出码 1，退出时无
  heap-use-after-free、无崩溃转储；剩余 LSan 退出泄漏摘要为致命路径既有行为，与本修复
  无关。
- macOS arm64 Release：parser/lexer/error/basic/module 聚焦双轮全部通过；六个拒绝用例
  退出码 1 不变。
- 远端 GC 压力轮的运行中 SIGABRT/SIGSEGV（不同测试、逐轮受害者不同）与压力破坏族已知
  画像一致，不属本票。

## 审计方验收记录（2026-12-30）

macOS 判据通过；Linux ASan 判据轮本轮没有执行（没有在 Linux 构建主机上做 ASan 构建），维持 tofix。

## 开发方补验记录（2026-12-31）

- Linux x86_64 构建主机，gcc 12，树 `ad60f77b4`，`bash build.sh -A` 构建返回码 0；
  `ASAN_OPTIONS=detect_leaks=0 output/bin/al <用例>` 运行六个拒绝用例（`tests/error/test_nested_capture_chain_cycle.al`、
  `tests/error/test_nested_mutual_recursion_cycle.al`、`tests/coroutine/test_co_call_kwargs_negative.al`、
  `tests/coroutine/test_co_kwargs_closure_shadow_reject.al`、`tests/coroutine/test_co_kwargs_rebind_reject.al`、
  `tests/coroutine/test_co_kwargs_shadow_reject.al`）：六个用例退出码都是 1，输出里没有 `AddressSanitizer`、`SEGV` 或
  `Deadly signal` 行。关闭 LeakSanitizer 只为排除致命路径退出时既有的泄漏摘要，不影响 use-after-free 的判定。

## 审计方验收记录（2027-01-02）

12-30 未能完成的 ASan 验证已在本轮完成。Linux x86_64 ASan 构建（树 `4a01c033` 的独立工作树）上六个用例
`test_nested_capture_chain_cycle.al`、`test_nested_mutual_recursion_cycle.al`、`test_co_call_kwargs_negative.al`、
`test_co_kwargs_closure_shadow_reject.al`、`test_co_kwargs_rebind_reject.al`、`test_co_kwargs_shadow_reject.al` 都以退出码 1 按预期
被拒绝，输出里没有 sanitizer 报告。这些守卫在三平台套件运行的每一轮通过。
