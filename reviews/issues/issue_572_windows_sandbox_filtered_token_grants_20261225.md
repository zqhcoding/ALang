# 572 — [安全沙箱/中] Windows 下 UAC 过滤令牌运行套件时 AppContainer 启动器授权链静默失败

- **分类**: 安全沙箱（Windows AppContainer 启动器）/ 套件运行环境
- **风险**: 中（过滤令牌下安全沙箱守卫确定性判负，且失败形态是子进程 rc=1 的间接表象，
  非直接诊断；交互提升会话全绿，功能本身无安全隐患面——失败方向是拒绝服务而非越权）
- **日期**: 2026-12-25
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-26 开发方启动器与套件加固完成，待审计方验收；记录见
  `reviews/issues/tofix_issue_572.md`）

## 现象（实测，Windows 主机，树 a46b1f375）

计划任务（schtasks 交互令牌）驱动 `tests/run.ps1` 全量轮：
`tests/safety/test_safety_sandbox_os.al` 与 `tests/safety/test_safety_sandbox_os_net.al`
在全部三个运行模式轮确定性判负，断言现场为守卫第 139 行
`assert(rc == 0, "Windows sandbox child failed: 1")`。同一工作区交互（ssh 会话，提升令牌）
单跑与 `-Test` 聚焦轮三轮全绿；`/RL HIGHEST` 计划任务重跑全绿（见下方验证）。

失败子链（插桩探针捕获启动器真实报错，重定向 NUL 掩盖了它）：

1. 策略 scratch 落在用户 TEMP（用户属主、ACL 干净）时：授权与 Low 完整性标签全部成功，
   容器子进程启动，但 `import fs` 报 `Module 'fs' not found` 退出 rc=1。探针同时观测到
   `[module_path.cc:265 ModuleCacheFilePath] failed to create cache dir ... Access is denied`
   （入口目录仅授予读，缓存目录创建被拒——此为非致命 WARNING，但与模块加载失败同现场）。
2. 策略显式包含 `<checkout>/output/lib` 时：启动器直接
   `al: sandbox-os: cannot grant access to <checkout>/output/lib (win32 error 87)`，
   失败关闭，容器子进程根本未启动。
3. scratch 落在仓库树（`<checkout>\dist`，Administrators 属主）时：启动器
   `al: sandbox-os: cannot set the Low mandatory label (win32 error 5): .../write`，
   失败关闭。

## 根因（实测确认，非推断）

- Windows 检出根（`<checkout>`）属主为 `BUILTIN\Administrators`（检出由提升进程创建）；DACL 为
  Administrators:(F)、Authenticated Users:(M)、Users:(RX)。icacls 的 Modify 不含
  WRITE_DAC 与 WRITE_OWNER。
- schtasks 交互令牌任务运行于 **UAC 过滤令牌**（Medium 完整性，`whoami /groups` 实测
  `Mandatory Label\Medium Mandatory Level S-1-16-8192`；`whoami /priv` 无
  SeSecurityPrivilege）；交互 ssh 会话为 **High 完整性完整令牌**（`S-1-16-12288`）。
- 启动器必须对解释器树（`output`、`output\bin`，隐式授予）与策略路径写 DACL ACE 并对写
  路径写 Low 强制标签才能让容器子进程读到运行时闭包。过滤令牌上这些写操作对
  Administrators 属主路径全部失败（icacls /remove 亦被拒绝），而对用户 TEMP 路径成功。
- 启动器对**隐式授予（解释器树）的失败采取静默忽略**（`GrantPathAccess` 返回值被丢弃），
  于是容器子进程带着不可读的 `output/lib` 启动，首个 import 即失败——rc=1 的间接表象
  掩盖了真实的授权失败。
- 残留观察：w2 机器 `LOCALAPPDATA\Packages` 曾累积 43 个 `alang.sandbox.*` 残留 profile
  （启动器失败路径跳过 `DeleteAppContainerProfile`）；清理后失败不变，非本因，但失败路径
  不清理 profile 是伴生缺陷。

## 影响面

过滤令牌上下文（schtasks、非提升 CI 代理、非提升终端）下，只要解释器树属主不是当前用户
（或用户无 WRITE_DAC/WRITE_OWNER），Windows 安全沙箱守卫必然判负且报因不可见。交互提升
会话不受影响。

## 修复方向

1. 启动器把隐式授予改为显式校验：授予失败时以明确的启动器错误（指明路径、令牌完整性级别、
   属主）失败关闭，取代子进程 rc=1 的间接表象。
2. 标签写路径（error 5）可先经属主权利通道自授权 WRITE_OWNER（属主恒有 WRITE_DAC）后重试
   一次；仍失败则按 1 报告。
3. 套件侧：`tests/run.ps1` 在计划任务/服务上下文运行时若检测到过滤令牌 + 仓库树不可授权，
   应在套件头部给出一次性 WARNING 指引（`/RL HIGHEST` 或将检出移至用户属主路径）。
4. 失败路径补 `DeleteAppContainerProfile` 清理，消除 profile 残留累积。

## 复现命令（Windows 主机）

```
cd <checkout>
schtasks /create /f /tn alang_single_test /tr "cmd /c cd /d <checkout> && powershell -NoProfile -ExecutionPolicy Bypass -File tests\run.ps1 -Test safety\test_safety_sandbox_os.al > dist\single_test.log 2>&1" /sc once /st 23:59
schtasks /run /tn alang_single_test
# dist\single_test.log：三个模式轮全 FAIL，断言 "Windows sandbox child failed: 1"
# 对照（提升令牌）：schtasks /create /f /rl HIGHEST ... 全绿
```

## 验证（2026-12-25，`/RL HIGHEST` 提升令牌全量重跑）

以 `schtasks /create /f /rl HIGHEST` 重跑全量套件：两条安全沙箱守卫在三个模式轮全部 PASS
（其余剩余失败为 mem-suite string_join 的 #510 既有画像与 #561 族单轮翻转，与本单无涉）。
失败画像随令牌类型翻转、与目录属主精确对应，根因定论。

## 修复落点（2026-12-26，6910bf7d1 后续提交）

修复方向 2（标签写失败的属主权利自授权重试）经机理核实不适用：标签写要求调用方为属主
（过滤令牌对 Administrators 属主路径连 WRITE_DAC 都没有，不存在任何自授权通道），而用户
属主路径的标签写本就成功——该重试没有任何可命中的场景，故不实现，补救以方向 1/3 的显式
诊断替代。其余三项全部落地，Windows 主机实测（worktree 根用户属主、output\bin 子树
Administrators 属主的混合形态）：

1. 启动器显式校验（`lang/cli/sandbox_win.cc`）：隐式授予（解释器树/策略/脚本）改为
   显式校验；`GrantPathAccess` 增 errCode 出参（LocalFree 不保留 LastError，失败码必须
   在失败调用点即取）；全部授权/标签失败 fail closed 并给出"路径 + win32 错误 + 补救
   指引（提升 /RL HIGHEST 或移至用户属主路径）"。过滤令牌 schtasks 实测原诊断：
   `cannot grant read access to ...\output\bin (win32 error 5) (...)`，容器子进程不再
   带不可读闭包启动，rc=1 间接表象消除。
2. 失败路径清理（同文件）：新增 failClosed 收口（回收已授予 ACE、FreeSid、
   `DeleteAppContainerProfile`），策略加载、exec 白名单、授权、标签、定位自身、管道、
   属性表、CreateProcess 九类失败路径全部经此清理。实测过滤令牌失败运行前后
   `LOCALAPPDATA\Packages\alang.sandbox.*` 计数不变（10→10），残留累积消除。
3. 套件头部警示（`tests/run.ps1`）：非提升令牌下检测仓库根或 `output\bin` 属主非当前
   用户（混合属主形态实测以 output\bin 命中），头部一次性 WARNING 给出补救指引；提升
   会话与用户属主检出不受影响，`-List` 不触发。
4. 守卫诊断面（`tests/safety/test_safety_sandbox_os.al` Windows 分支）：沙箱子进程输出
   改为落盘回读，断言消息携带启动器/子进程 stderr——过滤令牌下断言现场即完整启动器
   诊断，不再只有 rc=1。macOS/Linux 分支形态不变。

回归：提升令牌（交互 ssh）`-Test` 两条安全守卫各三模式轮全绿（新守卫与新启动器）；过滤
令牌（schtasks 交互令牌）实测 WARNING + fail-closed 诊断 + 无新残留。
