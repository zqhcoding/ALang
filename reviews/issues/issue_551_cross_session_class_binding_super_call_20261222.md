# Issue #551: [cache·高] 跨进程共享模块缓存后，类限定超类调用（Parent.method() 惯用法）绑定到子类覆写，造成无限递归

- 类别：字节码缓存（跨进程模块缓存与类身份绑定）
- 风险：高（下游宿主仓库的测试套件在 AUI 模块源码有任何改动后即确定性失败；单测逐个跑全部通过，套件连续跑必然复现）
- 日期：2026-12-22
- 状态：open（2026-12-23 机制核对：原身份编号假设证伪，见文末记录；待下游环境复现）

## 现象（实测，macOS arm64，部署版 `output/bin/al`；AUI 与下游宿主仓库都停在各自的已提交 HEAD，无任何未提交改动）

下游宿主（一个与 AUI 同级 checkout 的文件管理器宿主，`AL_MODULE_PATH` 含 AUI 源码根与 AUI native 库）的 UT 套件在连续执行时，shell 系测试确定性崩溃：

```text
[AL3001] fa/findbar.al:22:32: RuntimeError: maximum recursion depth exceeded (limit 10000)
            return ["FaFindBar"] + AuiFindBar.ClassNameChain()
Stack trace: FindBar::ClassNameChain (fa/findbar.al:22) x10000
```

`fa/findbar.al:22` 是下游惯用的类限定超类调用（`AuiFindBar` 是 `import aui/widget/ext/find_bar.FindBar as AuiFindBar` 的类名绑定）：它应当执行 AUI `FindBar::ClassNameChain`（返回 `["FindBar"] + Widget.ClassNameChain()`），实际却再次进入下游 `FindBar::ClassNameChain` 自身，无限递归。同样的崩溃出现在 `fa/menubar.al`（`FaMenu` → `Menu`）与 `fa/header.al`、`fa/dialogs.al` 的全部类限定超类调用站点上。崩溃的不是"缓存过期报错"，而是**错误绑定后真的执行了子类方法**。

## 确定性复现（三条命令）

宿主测试套件的 UT 目录所有测试共享同一个入口目录缓存（`tests/ut/.alc`）。缓存清空后：

```sh
# 1) 会话序列：按字母序连续跑 UT，前 27 个全部通过，到 ut_shell_ctx.al 即无限递归，
#    其后 shell 系测试全部同样崩溃：
cd <宿主 checkout> && bash tests/run.sh

# 2) 最小两步：先跑毒化入口，再跑受害者入口（共享同一入口目录缓存）
rm -rf <宿主 checkout>/tests/ut/.alc
al tests/ut/ut_mdeditor.al      # 通过（它编译并缓存了 fa/menubar → aui Menu 等链）
al tests/ut/ut_shell_ctx.al     # 无限递归（它编译 fa/findbar 并做类限定超类调用）

# 3) 对照：只跑受害者（缓存新鲜，全部绑定在自己的会话里完成）——通过
rm -rf <宿主 checkout>/tests/ut/.alc
al tests/ut/ut_shell_ctx.al     # 102/102 通过
```

逐个二分得到的毒化入口：`ut_mdeditor.al`、`ut_mdoutline.al`、`ut_menu_model.al`（共同点：会话里编译了"子类 + 类限定超类调用"的模块链，如 `fa/menubar.al` 的 `FaMenu → Menu`）。受害者：`ut_shell_ctx.al` 及其后全部 shell 系测试（`fa/findbar.al` 的 `FaFindBar → FindBar` 在受害者会话里新编译）。`tests/ut/.alc` 每次清空后单跑受害者必过，说明字节码本身没有损坏——损坏发生在**跨会话复用缓存 + 会话 B 新编译子类**的组合上。

## 已排除

- 不是宿主工作区改动：AUI 用 `git worktree` 检出干净的 HEAD 复跑同一套件，同样复现；宿主工作区本身是干净的。
- 不是源码语法问题：清缓存后每个测试单独跑全部通过；受害者的全部断言在单跑下正确。
- 不是 AUI 的行为改动：AUI 自己的测试套件（同样共享 `tests/ut/.alc` 的多会话布局）在改动前后全部通过；崩溃只出现在下游"多个自定义子类 + 类限定超类调用"的类图上。

## 最小化排查（未能在小规模下复现）

`tests/cache/cross_session_super_call/` 保留了最小化尝试：一条基类链（Grand → Base → Mid，两级类限定调用），会话 1 编译并缓存该链 + 一个兄弟子类 Sib（同款超类调用），会话 2 定义新子类 Sub(Mid) 并调用。实测会话 2 输出正确（`["Sub", "Mid", "Base", "Grand"]`），缺陷在该规模下不复现。触发环境与它的差异：下游类图有 40+ 个模块、多层混入（ScrollableMixin）、每个子类各带一个类限定调用站点，且会话 A 缓存的链与会话 B 新编译的类分属不同的仓库根。

## 推测方向（供定位参考）

类限定调用 `Class.method()` 在编译期解析为类身份引用；跨进程复用 `.alc` 时，会话 B 新编译的类（FaFindBar）与会话 A 缓存的类（FaMenu、Menu、FindBar…）的身份编号发生了重叠或错位，导致 `AuiFindBar.ClassNameChain()` 的静态绑定在运行期落在错误的类上（表现为绑定到子类自身）。缓存键按"解析后的文件路径"计算（AUI 仓库 AGENTS.md 口径），会话 A 与会话 B 的模块源文件完全一致，键相同、字节码被复用，而类身份没有随会话稳定。

## 复现脚本

```sh
# 需要两个同级 checkout：本仓库（alang）、AUI（HEAD）、下游宿主（HEAD）
rm -rf <宿主 checkout>/tests/ut/.alc
cd <宿主 checkout>
AL_MODULE_PATH="$PWD/../aui:$PWD/../aui/native/lib" <alang checkout>/output/bin/al tests/ut/ut_mdeditor.al   # 通过
AL_MODULE_PATH="$PWD/../aui:$PWD/../aui/native/lib" <alang checkout>/output/bin/al tests/ut/ut_shell_ctx.al  # 无限递归
```

## 2026-12-23 开发方机制核对（假设更正与复现面实测）

对绑定机制逐层核对后，原单"推测方向"一节的身份编号假设不成立，更正如下：

1. 类限定超类调用（`Alias.method()` 惯用法）编译为 `Inst_CallMethodExplicit`，操作数是
   `this`、**目标类名字符串**（别名映射到的定义名）与方法名字符串（EmitParentClassMethodCall，
   expr_containers.cc）。运行期按类名解析（FindClassCodeIndex）后查该类的 methodTableFlat。
   绑定路径上不存在任何"类身份编号"——跨会话缓存不会使编号错位，因为这个机制根本不使用编号。
2. FindClassCodeIndex 对入口层同名类按"最近编译者胜"向后搜索，跨模块同名类确实存在解析
   歧义的设计面；但模块类走独立的模块代码数组与模块限定解析路径，实测同名冲突在模块形态下
   不改变绑定结果（见下）。
3. 复现面实测（macOS arm64，当前 HEAD，三条形态全部正确绑定）：
   - 原单的最小化尝试（`tests/cache/cross_session_super_call/`，异名链）：会话 2 输出正确。
   - 新增同名最小形态：下游子类与被继承的 AUI 类同名（`class FindBar extends AuiFindBar`，
     AUI 类也叫 FindBar），单会话与跨会话均输出正确。
   - 新增规模形态（`tests/cache/cross_session_super_call/namemod/`，16 个 AUI 类、两层
     混入、每级一个类限定调用、双模块根、下游两类与 AUI 同名、入口目录缓存跨会话共享、
     子类位于模块而非入口脚本）：单会话、两会话、反盐序列全部输出正确。
4. 结论：#551 报告的下游现象按单内复现命令是确定性的，但触发面在下游宿主环境，本仓库内
   三个探针形态均不可达；原假设（身份编号错位）被实测证伪，已按上述机制更正。绑定歧义的
   真实面（入口层同名类的最近者胜）仍是一个待下游复现后核对的候选——若下游的递归发生在
   入口脚本层的同名类上，歧义即根因；若发生在模块层，则需要按"别名到定义名映射在缓存加载
   路径上的记录时序"重新下探。
5. 后续动作：需要下游宿主以环境变量驱动的两 checkout 复现（原单复现命令已符合
   环境变量取值规范），取得后先抓递归帧的 code.name 与 filename 归属（哪个类的哪个模块）
   再定位绑定面。

状态维持 open：现象待下游环境复现，机制假设已更正，探针已入库。
