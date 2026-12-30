# 494 — [编译器/中] Linux 下前端致命路径退出时解析器 AST 池读已释放缓冲（heap-use-after-free，SIGSEGV）

- **分类**: 编译器 / 解析器 AST 池生命周期。Linux x86_64 上稳定复现；macOS arm64 未复现
  （退出清理顺序差异）。
- **风险**: 中。前端致命（编译期拒绝、语法错误等）路径退出时崩溃：错误信息已正确打印、
  退出码语义被 SIGSEGV（139）破坏；ASan 构建报 heap-use-after-free。
- **日期**: 2026-12-17
- **状态**: tofix（2026-12-30 审计方本轮未能完成验收，维持 tofix）
- **原状态记录**: tofix（2026-12-17 开发方修复，待审计方验收）

## 症状（实测）

Linux x86_64 Release 构建下，任何走前端致命路径退出的脚本以 SIGSEGV（139）终止
（预期退出码 1）。树内六个立为期望拒绝的用例全部命中：`tests/error/` 两个嵌套捕获环
拒绝用例与 `tests/coroutine/` 四个 kw 实参拒绝用例；三类目套件在远端三平台复验的
每个轮次稳定失败（六用例 × 三轮）。ASan 构建下的报告：

```
ERROR: AddressSanitizer: heap-use-after-free
    #0 lang::parser::ClearExprPool() lang/c/parser/ast_node.cc:72
    #1 lang::parser::(anonymous namespace)::AstPoolCleaner::~AstPoolCleaner()
    #2 __run_exit_handlers
freed by:
    #0 operator delete(...)
    ... std::vector<ExprNode*>::~vector()
```

## 根因

AST 池此前是全局 `std::vector`，由一个静态存储期的 `AstPoolCleaner` 在进程退出时
统一释放。池改为 thread_local（并发编译修复的一部分，macOS TSan 验证批）之后，
主线程的 thread_local 对象析构与静态对象析构在退出时的先后顺序由平台运行时决定：
glibc 的退出序列先跑 vector 自身析构（释放节点指针数组的缓冲），再跑
`AstPoolCleaner` 的析构——后者再调用 `ClearExprPool()` 遍历同一个池，读到已释放
的缓冲，并在其后的 `free(expr)` 上触发 glibc 的无效指针 abort（GC 压力轮的
SIGABRT in free 形态同源）。正常路径每个解析结束都会清空池，退出时池为空、
即使读到悬空缓冲也无节点可读，因此只有"致命路径退出时池里仍留有节点"的用例命中。
macOS 的退出序列顺序相反（先静态对象后 thread_local），同样的代码不崩——
这就是三平台差异的全部来源。

## 修复（2026-12-17，开发方）

池的节点释放收归池对象自身：`ExprNodePool`/`StmtNodePool` 两个 thread_local 包装
结构，析构函数先释放全部节点、再由成员 vector 释放自己的缓冲——顺序由类型自身
保证，不再依赖任何跨对象清理顺序。静态 `AstPoolCleaner` 删除。附带收益：
worker 线程退出时其线程本地池的节点此前无人释放（旧静态清理器只清主线程持有
的全局池），现在随线程退出自动释放。`ClearExprPool`/`ClearStmtPool` 公共入口
语义不变（清当前线程的池），`ExprList()`/`StmtList()` 返回值不变。

## 验证记录（2026-12-17）

- Linux x86_64 ASan 构建：六个拒绝用例全部恢复预期退出码 1，退出时无
  heap-use-after-free、无崩溃转储；剩余的 LSan 退出泄漏摘要（519KB，444 处）为
  致命路径既有行为（编译器结构在 fatal 抛出后不回收），与本修复无关。
- macOS arm64 Release：parser/lexer/error/basic/module 聚焦双轮全部通过；
  六个拒绝用例退出码 1 不变。
- 说明：远端 GC 压力轮曾观测到一组运行中 SIGABRT/SIGSEGV（不同 gc/native 测试，
  逐轮受害者不同），ASan 下 13 轮未复现，与 #445 压力破坏族的已知画像一致
  （Release/时序敏感、ASan 不复现），不属本票。

## 复现命令

Linux x86_64（修复前）：

```
output/bin/al tests/error/test_nested_capture_chain_cycle.al   # 退出码 139（预期 1）
```

ASan 构建下同一命令给出 heap-use-after-free 报告（栈见上）。
