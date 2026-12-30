# tofix_issue_571 — SPEC 子运行器 stderr 丢弃与 fixture 就绪判定加固（#571）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-25 开发方加固完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_571_spec_delay_fixture_stale_listener_20261225.md`

## 根因

`tests/SPEC/run.sh` 的就绪循环在探针命中后执行 `exec 3>&- 3<&- 2>/dev/null || true`：
`exec` 的重定向对 shell 持久，`2>/dev/null` 把子运行器自己的 stderr 从此丢进 /dev/null
（实测：`bash -x` trace 在该 exec 后消失，exec 之后的 `echo >&2` 不可见）。同时就绪
判定只做裸 TCP connect、不检查自身服务进程存活，fixture 服务的 stderr 被丢弃——
端口被陈旧监听者占用时，运行器对"自己的 fixture 没起来"毫无感知，http 用例以
connection refused 的不可诊断红面收场。

## 加固内容（`tests/SPEC/run.sh`）

1. 移除就绪循环里的 fd 关闭 exec——探针 fd 在子 shell 退出时自动关闭，父 shell 的
   关闭既多余又带来持久重定向（这才是 stderr 丢弃的根源）；改写后运行器 stderr 全程
   有效。
2. 启动前预检端口占用：有监听者即打印命名 ERROR（提示陈旧 fixture/端口占用）并跳过
   自启；预检 + 等待期活性检查（`kill -0`）构成所有权证明——两个监听者不能共存，
   "自身服务存活且探针通过"即自身服务持有端口。
3. 自身服务在等待期退出（bind 竞窗）时，打印命名 ERROR 并附服务 stderr（重定向到
   mktemp 文件，用后删除）；`cleanup` 的 kill 只在服务存活时执行。
4. fixture 服务的 stderr 从 /dev/null 改为落盘，失败可归因。

## 守卫

无新增守卫（套件基建行为；`bash tests/SPEC/run.sh` 的两条路径即验证）。

## 验证记录（2026-12-25，macOS 本地，bash 3.2）

- 失败路径：自限寿服务占用 19199 后运行器，首行即
  `ERROR: port 19199 is already in use (a stale fixture from a killed earlier run?) ...`，
  无自身服务启动（修复前同场景静默进入用例轮）。
- 正常路径（端口空闲）：无 ERROR/WARNING，473/473 通过，退出码 0。
- stderr 存活性：`bash -x` 下 trace 在就绪循环之后仍然可见（修复前该点之后 trace 全部
  消失），最小复现中 exec 后的 `echo >&2` 输出恢复可见。
- 附带确认：fixture 的 lifetimeSec 自停特性工作正常（5 秒限寿探针按时自停；早前
  600 秒实例的停止迟到属空闲阻塞泵下的调度延迟，不影响契约，未立案）。

## 审计方验收记录（2026-12-30）

运行器修正读码成立：`tests/run.sh` 三条期望路径与 SPEC 运行器一致，无需专属守卫。
