# 438 — [模块/低-中] AL_MODULE_PATH 多路径守卫断言 sys.path[0] 为首个注入项，实际为入口脚本目录

分类：模块搜索路径 / sys.path 组合顺序。风险：低-中。日期：2026-12-07。状态：resolved（2026-12-07 审计方处置：fixture 断言改为规范组合——实测 sys.path[0] 为入口目录、[1]/[2] 为注入项（空条目跳过）、后续 lib/系统目录，运行时与现行规范一致；同名遮蔽断言保留；守卫直跑 PASS，module/control_flow 聚焦回归 78/78 三轮全绿）。

## 现象

`tests/module/test_module_path_multi.al` 驱动子解释器（fixture
`tests/module/modules/mpath_child/child.al`），注入两段式 AL_MODULE_PATH（含空
条目）后断言 sys.path 镜像该变量的拆分：`sys.path[0] == dirA`。实际 sys.path[0]
是子脚本入口目录（`<checkout>/tests/module/modules/mpath_child`），断言失败，
父进程判 `child run failed (exit 1)`。

## 契约与定界

现行规范（§13.1.13 与 sys.path 词条）明确组合顺序：入口脚本目录、AL_MODULE_PATH
各项、解释器相对 lib 目录、POSIX 系统模块目录；AL_MODULE_PATH 词条亦写明插入位置
在"入口目录之后、二进制相对 `../lib/` 之前"。运行时观察与规范一致（sys.path[0] =
入口目录，后续含注入项）。守卫 fixture 由 60d8c5404（2026-11-09，AL_MODULE_PATH
多路径拆分提交）按"env 项从 sys.path[0] 起"的旧序编写，与现行规范文本相悖。

A/B 定界：#435 修复树 stash 后重建复跑同样失败——预存在，与 #435 修复无关。
时间窗备注：守卫引入于 2026-11-09，入口目录占 sys.path[0] 的行为可能在 2026-12-03
前后（eval 导入入口目录锚定相关改动）定型；需 bisect 确认"守卫曾经全绿"的具体
区间，若确认引入即红，则纯为 fixture 预期错写。

## 影响

聚焦套件 module 类别常红一张（该单约 30s，套件时延显著）；sys.path 组合顺序的
守卫面缺位。

## 处置方向

fixture 改为断言规范组合：sys.path[0] 为入口脚本目录，其后按序为注入的 dirA/dirB
（相对序保持、空条目忽略）；"首个命中生效"的同名遮蔽断言保留（修复时复核导入
解析的搜索序不受影响）。若 bisect 发现运行时组合序确曾变化且现行规范文本滞后，
则反向修规范，定论前先在单内记录证据。

## 复现

macOS arm64；AL_BIN 指向 output/bin/al：

```sh
AL_MEM_DEBUG=0 TMPDIR=/tmp timeout 200 "$AL_BIN" tests/module/test_module_path_multi.al
```

实际退出码 1；决定性输出（fixture child.al:15，路径已中性化）：
`AssertionError: sys.path[0] must be the first entry, got <checkout>/tests/module/modules/mpath_child`。
