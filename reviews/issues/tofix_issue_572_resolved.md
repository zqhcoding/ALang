# tofix_issue_572 — Windows 过滤令牌沙箱授权失败：启动器 fail-closed 诊断 + 套件警示 + profile 清理（#572）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-26 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_572_windows_sandbox_filtered_token_grants_20261225.md`

## 根因回顾

UAC 过滤令牌（schtasks 交互令牌、非提升 CI 代理）对 Administrators 属主的解释器树没有
WRITE_DAC，标签写的属主检查同样被 deny-only 成员资格挡住；启动器对隐式授予失败静默忽略，
容器子进程带着不可读闭包启动后首个 import 即 rc=1，把真实的授权失败掩成间接表象。

## 修复内容

- `lang/cli/sandbox_win.cc`：
  - `GrantPathAccess` 增 errCode 出参（失败码在失败调用点即取，不再被后续 LocalFree
    覆盖）；隐式授予显式校验，全部授权/标签失败 fail closed，错误文案携带路径、win32
    错误码与补救指引（提升 `/RL HIGHEST` 或移检出至用户属主路径）。
  - 新增 failClosed 收口：回收已授予 ACE、FreeSid、`DeleteAppContainerProfile`；策略
    加载、exec 白名单、授权、标签、定位自身、管道、属性表、CreateProcess 等失败路径
    全部经此清理，消除 `LOCALAPPDATA\Packages\alang.sandbox.*` 每次失败运行累积一个
    profile 的伴生缺陷。
  - 修复方向 2（标签写失败后经属主权利通道自授权重试）经机理核实没有可命中场景：
    标签写要求调用方为属主，过滤令牌对 Administrators 属主路径连 WRITE_DAC 都没有，
    无自授权通道；用户属主路径标签写本就成功。不实现，以显式诊断替代（缺陷单修复落点
    节有机理记录）。
- `tests/run.ps1`：非提升令牌下检测仓库根与 `output\bin`（混合属主形态：根用户属主、
  构建产物子树 Administrators 属主）任一非当前用户时，套件头部一次性 WARNING 给出补救
  指引；`-List` 与提升会话不触发。
- `tests/safety/test_safety_sandbox_os.al` Windows 分支：沙箱子进程输出从 `>NUL` 改为
  落盘回读，断言消息携带完整 stderr——过滤令牌下断言现场即启动器诊断，rc=1 间接表象
  消除。

## 守卫

`tests/safety/test_safety_sandbox_os.al` / `test_safety_sandbox_os_net.al` 既有守卫即回归
面：提升令牌下 fail-closed 与清理路径不影响正常授权链（两条守卫三模式轮全绿），过滤令牌
下失败现场携带完整诊断。

## 验证（2026-12-26，Windows 主机，6910bf7d1 + 本修复）

- 过滤令牌（schtasks 交互令牌，守卫的等价探针 + 守卫本体）：启动器报
  `cannot grant read access to ...\output\bin (win32 error 5)` + 补救指引；守卫断言消息
  携带该诊断；套件头部 WARNING 命中 Administrators 属主子树；失败运行前后
  `alang.sandbox.*` profile 计数不变（10→10，既有的 10 个为修复前累积）。
- 提升令牌（交互 ssh）：两条安全守卫 `-Test` 各三模式轮全绿（新启动器 + 新守卫）。
- 全量平台轮（/RL HIGHEST）以修复后验证轮为准（运行中，结果记录于 baselines）。

## 审计方验收记录（2026-12-30）

守卫 `tests/safety/test_safety_sandbox_os.al` 与 `tests/safety/test_safety_sandbox_os_net.al` 在 Windows 构建主机（提升令牌）上直跑通过；失败收口与 profile 清理的修复读码成立。
