# tofix_issue_400 — 自解包（SFX）打包家族五形态修复（#400）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-04 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_400_pack_sfx_family_20261130.md`

## 根因

五个形态（详见发现单家族清单）：保留字子命令与 `--capability-scan` 在 SFX 分支之前派发
（嵌入程序被绕过）；解压根完全由环境变量决定且 Windows 属主校验恒真、euid 校验先于读树
（TOCTOU）；过期缓存清理按裸前缀匹配（tag 误删同名前缀目录）；ALPA 条目 exec 位从未设置
（提取后无 +x）；`--pack` 无同文件守卫（先 truncate 输出再读解释器，解释器被清零）。

## 修复内容

1. 保留字劫持：SFX 探针前移到一切派发之前，打包形态中二者作为普通参数原样转发给嵌入
   程序（C++ SFX e2e 断言 argc=3 全量到达）。
2. 缓存目录可控：Windows 属主校验落地（owner SID 与进程 token 的 TokenUser SID 比较），
   POSIX 维持 euid + 组/其他可写拒绝；提取完成后、加载前再做一次属主复检。
3. 前缀误删：新增 `IsSfxCacheEntryName`（tag + 恰一个连字符 + 16 位十六进制内容哈希的
   全名匹配），过期清理与卸载两处换用。
4. exec 位：`AlpaSource` 增加 `executable` 字段与来源探测，打包写侧置属性，双路径填充；
   Windows 恒 false。C++ e2e 断言提取后可执行。
5. 自毁守卫：`PackApp` 在任何工作区动作之前以 `fs::equivalent` 拒绝输出指向运行中
   解释器（含符号别名）。

## 守卫

`tests/cli/test_pack_family_guard.al`（五形态）+ ut/cli 新增用例。

## 验证记录（2026-12-04，macOS arm64）

- `bash tests/run.sh --fresh --single --only cli --with-suites`：cli 类别 + ut/cli +
  SPEC + mem/cache 子套件全绿（含缓存名匹配、exec 位 e2e、劫持转发、sibling-tag 幸存
  断言）；守卫三轮绿。
- Windows 实机（属主 SID 路径、SFX 提取）待远端验证批次确认。

## 审计方验收记录（2026-12-30）

守卫 `tests/cli/test_pack_family_guard.al` 在 macOS 与 Windows 构建主机上直跑通过；Windows 属主校验与提取路径随该守卫覆盖。ut/cli 子套件没有在本轮单独运行，记入审计报告。
