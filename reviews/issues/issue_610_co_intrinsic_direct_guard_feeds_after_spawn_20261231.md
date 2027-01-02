# issue_610: test_co_intrinsic_direct 的第 9 项在启动读协程之后才投喂输入

- **类别**: 测试守卫（`tests/coroutine/test_co_intrinsic_direct.al` 第 9 项）
- **风险**: 低（守卫自身的前提与输入契约不一致：在 Windows 的 stress 调度环境里间歇判负，全量套件的 stress 轮因此出
  现一次与实现无关的失败）
- **日期**: 2026-12-31
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-31 开发方在 Windows 构建主机的套件轮中发现并修复，待审计方验收）

## 现象

Windows x64 构建主机，树 `ad60f77b4` 的 release 构建，环境 `AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_MARK_VERIFY=1`，直跑
`tests/coroutine/test_co_intrinsic_direct.al`：两个不同构建各运行 128 次与 160 次，分别判负 5 次与 1 次。每次判负的输出相同：

```
Test 9: Direct co readLine() with feedInput inside a loop
c9.result: void
c9.done: true
AssertionError: assertion failed, got false
    assert(r9 == "hello")
```

同一主机 2026-12-31 的一次全量套件里，该用例在 stress 调度轮判负一次：退出码 -1，输出停在 `Test 9` 标题之后，没有
`c9.result` 行；同一天另一次全量套件的四个模式轮都通过。直跑没有出现过退出码 -1 的形态，出现的都是上面的断言形态。

## 原因

第 9 项先 `c9 = co readLine()` 再 `feedInput("hello")`。套件运行时标准输入已经处于文件结束，输入队列里的文件结束状态由
读入线程在某个时刻写入，程序无法把它与自己随后的 `feedInput` 调用排序。读协程在文件结束状态生效之后开始读取时，
`readLine()` 按输入契约返回 `void`（SPEC 中输入一节：文件结束是输入流的状态，读原语对文件结束返回 `void`）。默认调度下
协程要到主协程让出后才运行，投喂先于读取；`AL_CO_MN=2` 的立即并行与 stress 调度下，协程在投喂之前就开始读取，
结果取决于文件结束状态到达的时机。同一文件第 1 项的注释已经写明这条规则：并行运行时要在启动读协程之前投喂，
因为测试环境的标准输入可能已经关闭。

## 修复

第 9 项改为两段。直接形态 `co readLine()` 在启动之前投喂，断言读到投喂的行；另加一个在协程内部先 `feedInput` 再
`readLine()` 的函数形态，投喂与读取的顺序由程序自身决定。两种形态一起覆盖"协程上下文里的 `feedInput` 与 `readLine`"。

## 复现命令

修复前：

```
AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_MARK_VERIFY=1 output/bin/al tests/coroutine/test_co_intrinsic_direct.al
```

Windows 构建主机上重复运行约 30 到 80 次出现一次判负。

## 验收标准

同一环境下连续运行 160 次全部通过；`tests/coroutine` 类目四个模式轮通过。
