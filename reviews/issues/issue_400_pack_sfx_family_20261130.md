# Issue #400: [pack·中] 打包家族（run/--capability-scan 劫持/缓存目录可控/前缀误删/exec 位/--pack 自毁）

- **分类**: CLI 打包与自解压
- **风险**: 中（嵌入程序可被宿主参数绕过；不可信缓存根可换栽字节码；同名前缀误删他应用；--pack 输出指向解释器即自毁）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-11-30，读码发现；P4 批次）

## 家族清单

1. `--capability-scan` 与 `run` 子命令在 SFX 分支**之前**派发：`myapp run /tmp/evil.al` 运行任意脚本、`myapp --capability-scan x` 扫描外部文件，嵌入程序被绕过（打包契约承诺除 --install/--uninstall/--version 外逐字转发）。
2. 解压根完全由 `AL_SFX_CACHE_DIR` 决定；Windows 属主校验直接返回 true；euid 校验在读取树之前——可写该根的攻击者在校验后换目录（TOCTOU）栽入字节码。
3. 过期缓存清理与卸载按 `name.compare(0, prefix.size(), prefix)==0` 裸前缀匹配：tag "foo" 误删 "foo-bar-<sha>" 目录。
4. ALPA 条目 exec 位写入侧从未设置（AlpaSource 无 attrs 字段）：打包的可执行 helper 提取后无 +x，应用派生即 Permission denied。
5. `al --pack s.al -o $(which al)`：先 truncate 输出再读解释器 → 解释器被清零且报 read failed（无同文件守卫）。

## 修复方向

SFX 形态先截获保留字再转发其余参数；缓存根拒绝不可信/校验后重新验证（或读前 lstat 全链）；前缀匹配改为段精确（`tag-sha` 全名或下一字符不在 tag 字符集）；补 exec 位写入；PackApp 加同文件守卫。守卫：五形态（hijack、不可信根、前缀冲突、exec 位端到端、自毁守卫）。

## 修复记录（2026-12-04）

状态：tofix，等待审计方验收。五形态全部修复，代码提交见本节末尾。

1. 保留字劫持：`main.cc` 把 SFX 探针前移到一切派发之前，仅在非打包形态派发 `run` 与 `--capability-scan`；打包二进制中二者作为普通参数连同 argv 原样转发给嵌入程序（C++ SFX e2e 用例断言 `myapp run /tmp/evil.al` 的 argc=3、argv1=run 全量到达）。
2. 缓存目录可控：Windows 属主校验落地（`GetNamedSecurityInfoA` 取目录 owner SID，与当前进程 token 的 TokenUser SID `EqualSid` 比较），POSIX 维持 euid + 组/其他可写拒绝；提取完成后、加载前再做一次属主复检，收窄 check-then-use 窗口。
3. 前缀误删：新增 `IsSfxCacheEntryName(entryName, tag)`（tag + 恰一个连字符 + 16 个小写十六进制内容哈希段的全名匹配），`RetireStaleCacheEntries` 与 `DoUninstall` 两处换用；UT 断言 `foo` 不再清掉 `foo-bar-<16hex>`。
4. exec 位：`AlpaSource` 增加 `executable` 字段与 `SourceIsExecutable`（POSIX 读 owner-exec 位），打包写侧置 `kAlpaAttrExecutable`，`CollectDirSources`/`FlatFiles::Add` 双路径填充；Windows 恒 false。C++ e2e 断言打包 helper 提取后可执行。
5. 自毁守卫：`PackApp` 在任何工作区动作之前以 `fs::equivalent` 拒绝 `-o` 指向运行中解释器（含符号别名）；守卫脚本验证拒绝文案与退出码，且解释器完好、正常打包仍可运行。

验证：`bash tests/run.sh --fresh --single --only cli --with-suites`（cli 类别 + ut/cli + SPEC + mem/cache 子套件，ut/cli 全部用例含新增 `TestSfxCacheEntryNameMatching`、exec 位 e2e、hijack 转发、sibling-tag 幸存断言全绿）；守卫 `tests/cli/test_pack_family_guard.al` 三轮绿。macOS 侧完成；Windows 实机（属主 SID 路径、SFX 提取）待远端验证批次确认。
