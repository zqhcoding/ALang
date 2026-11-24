# Issue #302 — [cli/安全·高] 安全旗标错位（脚本路径之后）被静默吞掉：门控失效 rc=0（fail-open），与未知旗标的响亮 rc=1 不对称

- **分类**: CLI / 执行安全（capability 门 DX × fail-open 缺陷）
- **风险**: **高**——安全治理批次（0c60156ec..a984bfe4a）的核心承诺是宿主用
  `--permission`/`--no-*`/`--max-*` 构成沙箱边界；旗标写在脚本路径之后时
  argp 停止解析、旗标被静默丢弃——门控**完全失效**且 rc=0。宿主/agent
  拼命令行的常见错误（把旗标放到 `--` 分隔符之前但脚本名之后）直接把
  沙箱变成敞开运行，无任何信号。对安全门控，失败必须 fail-closed
  （响亮报错），静默 fail-open 是安全 DX 的反面教材。
- **日期**: 2026-11-20（蓝军 capability 攻击探针轮实测抓获）
- **状态**: **closed（2026-11-24 定案：命令行用法错误，非语言实现缺陷；
  缓解手段落树）**——界后透传是业界一致的 argv 契约（CPython/Java/Ruby/
  PHP/Perl/Lua/Node/Go 均把脚本路径之后的 token 原样交给脚本，无一家对
  「错位选项」报错），宿主按此契约组装命令行（tide 的 `al main.al --gui`
  即依赖该形态），先前的硬拒绝实现破坏了下游，已撤销。保留两项缓解：
  (1) 管控选项出现在脚本路径之后时 stderr 打一行警告（照常透传、rc 不
  变），让「门控没开」从无声变有声；(2) 新增环境变量 `AL_OPTIONS` 预置
  管控选项通道——宿主不经命令行也能把门控按住（先例 NODE_OPTIONS/
  JAVA_TOOL_OPTIONS）：空格分隔、先于命令行应用、命令行同名选项覆盖、
  清单类叠加、只收管控选项（其他内容直接报错退出）、设置后 stderr 打
  `Picked up AL_OPTIONS=...`、打包态单文件程序不读取。SPEC §19.8 与
  §20.11 同步更新；守卫 tests/cli/test_option_after_script_passthrough.al
  （六臂：错位布尔/短/带值旗标透传+警告、分隔符透传且不告警、旗标在前
  门控生效、普通运行无误报）与 tests/cli/test_al_options_env.al（五臂：
  env 门控生效、env 授权生效、非管控选项报错退出、短形 `-A` 接受、清空
  后无 pickup 标记）全过三平台轮。旧守卫
  test_option_after_script_reject.al 随硬拒绝一起撤销。

## 观测行为（实测，HEAD `4f6573c71`，macOS arm64 release）

```bash
# 默认拒绝矩阵探针（--permission 在脚本后 → 门未开）：
al /tmp/probe_cap_matrix.al --permission
#   fs.write 实写成功、spawn/eval/gc.collect 全放行，rc=0，零警告

# 对照 1（旗标在前，门生效）：al --permission /tmp/probe_cap_matrix.al → 7/7 deny
# 对照 2（未知旗标在前，响亮报错）：al --totally-unknown-flag script.al → rc=1 + usage
# 对照 3（unknown flag 在脚本后）：同样静默（argp 语义，见根因）
```

实测矩阵（7 项门控能力全部放行、rc=0、无诊断输出）：

```
fs.read=allowed  fs.write=NO-DENY  net.connect=allowed
env.read=allowed  spawn=NO-DENY  eval=NO-DENY  gc.collect=NO-DENY
```

## 根因

POSIX argp 解析器在遇到第一个非选项参数（脚本路径）后默认停止解析
剩余 argv；`--permission` 等旗标落在脚本路径之后时既不进能力策略也
不报错，被当作未消费的自由参数静默丢弃。Windows 自研解析器
（GetOptionsWin）行为未验证（待 Windows 主机轮补测）。SPEC §20.11 配方表只记载了
「带值选项后面直接跟脚本文件名会被当作选项自己的参数」，未覆盖布尔
安全旗标的错位形态。

## 影响面

- `--permission`、`-A`、`--no-*` 全族、`--allow-*` 全族、`--max-*` 配额、
  `--timeout-ms`、`--capability-scan`——所有执行治理旗标在错位时静默失效；
- 下游宿主以「rc=0 + 正常输出」确认沙箱生效，实际全程未门控。

## 修复方向（建议）

1. **fail-closed**：脚本路径之后出现任何形如 `--xxx` 的 token 且未经过
   `--` 分隔符时，编译期/启动期响亮报错（`unknown option after script
   path — options must precede the script (use '--' to separate script
   arguments)`，rc=1）；
2. 或至少：`--permission`/`--no-*`/`--max-*` 等治理旗标在脚本路径后出现
   即报错（白名单从严，自由参数不收窄）；
3. SPEC §20.11 配方表补「旗标必须全部位于脚本路径之前」条目 + 守卫钉
   （错位形态 rc=1）。

## 复现命令

```bash
printf 'import fs as f\n<: f.readFile("/etc/hostname")\n' > /tmp/gated.al
al /tmp/gated.al --permission        # 静默放行 rc=0（fail-open 缺陷）
al --permission /tmp/gated.al        # CapabilityError rc=1（预期）
```

## 复现测试用例

`tests/cli/`（新守卫：错位形态 rc=1 + 治理旗标白名单报错文本，随修复
落盘；蓝军探针 `probe_cap_matrix.al` 配方内嵌单据）。

## SPEC 引用

SPEC_zh §20（执行治理）、§20.11（配方表注意事项）、§18（CLI 选项表）。

## 源码证据

`lang/cli/options.cc` argp 解析分支（ParseOption → argp 默认参数重排
停止点）；Windows 臂 GetOptionsWin 待 Windows 主机会话补验证。
