# Issue #351: [tests·中] 守卫强度强化批次（11 项，断言不钉住修复契约）

- **分类**: 测试守卫（强度）
- **风险**: 中（守卫在修复被回退时仍绿，失去回归价值）
- **日期**: 2026-11-30
- **状态**: resolved（2026-11-30，全 11 项落地。G3 随票 348（audit 恰一条 + resource + 双信号臂）；G4 随票 349（errno 22 + same file 消息 + 硬链接 + 错误类型稳定段）；G5 随票 345（loop 消息/errno/目标未建/菱形/quota 双臂）；G8 随票 346（tilde + 尾分隔符臂）+ 全矩阵守卫 `test_fs_symlink_root_spellings.al`；G11 的 fs_tilde os 臂随票 347，scan 侧补 os.chDir/chmod 段。本票直接落地：G1 static_file 截断落在存在文件形态 + 外部内容不泄漏；G2 fs_gate_matrix 跨根两臂（renameCross/copyFileCross/copyTreeCross × 仅授权源/仅授权目标）；G6 两个 child 打印 resource + 目的地断言、udp 目的段 SENT 确定性化；G7 quota 家族拒绝不留字节（handle 族 = open 已建但零字节契约）；G9 net 矩阵拆 AssertAllowed（确定性操作要求 OK，闭端口探测保留 SYS-ERR）；G10 udp_edges 第 4 段补 fire-and-forget 断言。fs/safety/socket+SPEC 焦点回归三模式轮全绿）

## 清单（G1–G11）

1. **G1** `test_capability_static_file.al` NUL 段：`/hello%00.txt` 截断为不存在的 `<root>/hello`，修复前也 404，守卫恒绿。补：截断落在**存在**文件上的形态（`/hello.txt%00x`）并断言无 BODY 输出；symlink 段补断言 `outside-content` 不出现。
2. **G2** `test_capability_fs_gate_matrix.al` both-paths 段：grant 与两路径同目录，未真覆盖"仅授权目标仍拒绝越界源/仅授权源仍拒绝越界目标"。补两臂。
3. **G3** `test_safety_signal_audit.al` 只查 `[CAPABILITY-AUDIT]` 存在。补：精确条数与 resource 字段（联动票 #348）。
4. **G4** `test_fs_copy_file_edges.al` 同文件段只断言 threw。补：`.errno == 22`、消息含 same file、硬链接用例（联动 #349）。
5. **G5** `test_fs_copy_tree_links.al` 自环段接受任意 OSError（无守卫时也以"path too long"绿）。补：errno/loop 消息、`<dst>/self` 未创建、菱形链接通过用例（联动 #345）。
6. **G6** `udp_send_child.al` 只打印 `.capability` 不查 `.resource`（票 335 承诺带目的地）；net 矩阵第 2/3 段 `|| GATE-OK` 容忍任何非能力异常。
7. **G7** `test_fs_quota_families.al` 容忍 writeFile/writeBytes/copyFile 目标被建但为空（应不存在）；handleTruncate 无落盘断言。
8. **G8** `test_fs_remove_dir_symlink.al` 悬空段只断言 threw；缺 `~/` 与尾分隔符拼写（联动 #346）。
9. **G9** `test_capability_net_gate_matrix.al` `AssertAllowed` 对确定性操作也接受 SYS-ERR（实现级异常与授权放行不可区分）。补 `OK` 断言。
10. **G10** `test_socket_udp_edges.al` 第 4 段无任何断言。
11. **G11** `test_capability_fs_tilde.al`/`test_capability_scan_open_static.al` 缺 os.chDir/chmod 侧（联动 #347 修复范围）。

## 修复方向

各修复票落地时同步补断言；纯断言项在本票内一次补齐。
