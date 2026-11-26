# tofix_issue_181 — 编译期 SIGSEGV：脚本尾部函数内的闭包实参触发
PushForwardLocalNames 越界写（下游 menubar UT 复现）

- **类别**: compiler / crash
- **风险**: high（任意达到触发规模的脚本编译即崩，无运行期规避）
- **日期**: 2026-10-13
- **状态**: resolved（2026-10-13 蓝军验收通过：真实下游复现 ut_menubar.al 17 函数 86/86 全绿 rc=0，修复前为编译期 SIGSEGV 139；test_closure_many_functions_compile_order 在 3 种模式下绿。本单据合并于本文件（协议偏差：无独立 issue 文件）。原记录 2026-10-13 顺序修正：CompileFunction 与 CompileClass 先 emplace 函数或类的 Code，再推 codeStack_ 与作用域栈。PushForwardLocalNames 的 CurrentCode() 类属性过滤器此前会读到保留但未构造的元素（fault 0x18 就是 parentClassCodeIndex 字段偏移；ASan container-overflow 同一位置）。下游 ut_menubar 17 函数 86/86 全绿，编译器越界自检守卫常驻

## 现象（实测）

下游仓库 FreeAccess（<FreeAccess checkout>）合入一批提交后，`tests/ut/ut_menubar.al`
编译即 SIGSEGV，进程 139 退出。同一二进制编译该文件的 16 函数裁剪变体可以通过，
完整 17 函数变体必崩，结果对函数顺序敏感。

崩溃堆栈特征（macOS arm64，`al` 2026-10-13 14:56 构建，含 3b5f6131）：

```
[CRASH] why: SIGSEGV
[ABORT] frame[3] al  Compiler::PushForwardLocalNames PPKNSt6parser8StmtNodeEm + 84
[ABORT] frame[4] al  Compiler::CompileFunction(Stmnt const*) + 3060
[ABORT] frame[5] al  Compiler::CompileAnonFunc(ExprNode const*) + 456
[ABORT] frame[6] al  Compiler::CompileCall(ExprNode const*) + 31316
[ABORT] frame[7] al  Compiler::CompileAssign(Stmnt const*) + 2092
[CRASH] fault addr: 0x0000000000000018   (mem around fault 全部 <unmapped>)
[CRASH] vm frame: (none - thread has not run a coroutine slice)   ← 纯编译期
[CRASH] gc rounds: (none collected yet)
```

## 触发条件（逐函数消去与二分实测）

被测脚本为下游 `tests/ut/ut_menubar.al`：17 个顶层测试函数，每个含
`AddShortcutItem(..., function(){...})` 形态的闭包实参，闭包捕获父作用域列表
并做下标赋值，见 TestActionWrapperOrder 的 `ran[0] = ran[0] + 1`：

1. 完整 17 函数：必崩；
2. 去掉 13 个函数中的任意一个（保留 16 个）：编译通过（82 项断言全绿）；
   但去掉另外 4 个（TestCursorRowSolid / TestOpenActive / TestPanelOpaque /
   TestSaveAs）中任意一个：仍崩；
3. 保留 TestSubmenuCascade（原文件最后一个函数）与前 16 个：必崩；把
   TestSubmenuCascade 移到文件最前：编译通过（81 项断言全绿）；
4. 仅取"必崩必需"的 5 函数组合：通过；结构相同的合成脚本（stdlib 自建类、
   同形态闭包，16 个前置加 1 个尾部）：通过。

结论指向：PushForwardLocalNames 的前向局部名收集在"编译单元累计规模加脚本
尾部函数"的组合下越界。这与 3b5f6131 引入的 forwardLocalNamesStack_ 预扫描
直接相关，崩溃栈就是该新代码；触发条件与函数数量阈值及函数顺序耦合，
不是特定 AST 形态单独可控。

## 复现命令

```
cd <FreeAccess checkout>
AL_MODULE_PATH=<ATUI checkout>/native/lib <alang checkout>/output/bin/al tests/ut/ut_menubar.al
# 退出码 139；dump 附件: al_crash_20261013T065944Z_5680.log（已随票据提交）
# 对照（16 函数裁剪变体，通过）:
sed -n '1,35p;125,145p;179,213p;214,237p;285,319p;320,345p' \
  tests/ut/ut_menubar.al > /tmp/mb16.al   # 顺序保持原文件相对次序
```

更细的消去矩阵生成脚本与中间产物见下游会话记录。关键对照是
`git -C <FreeAccess checkout> show e94f2bd:tests/ut/ut_menubar.al`：旧版同一文件
在同一二进制下编译通过，旧版不含 FA-MB-020 闭包块与新增断言。

## 影响范围

下游整套 UT 门被此崩溃挡住（ut_menubar 单点）；任何函数规模相近的真实脚本
同样会暴露。崩溃发生在编译期，与运行期 GC 和事件循环无关（gc rounds: none）。

## 根因方向

PushForwardLocalNames 的 m（stmt 数）或 forwardLocalNamesStack_ 条目在
跨函数累计状态下越界。重点检查两处：一是预扫描递归对闭包体（CompileAnonFunc
站点）父作用域名字集的索引边界；二是四站点推/弹配对在"函数体极大、尾部函数含
多个闭包实参"时的失衡（fault addr 0x18，即某容器基址加 0x18 的空引用或悬引用
解引用）。
