# Issue #551: [cache·高] 跨进程共享模块缓存后，类限定超类调用（Parent.method() 惯用法）绑定到子类覆写，造成无限递归

- 类别：字节码缓存（跨进程模块缓存与类身份绑定）
- 风险：高（下游宿主仓库的测试套件在 AUI 模块源码有任何改动后即确定性失败；单测逐个跑全部通过，套件连续跑必然复现）
- 日期：2026-12-22
- 状态：tofix（待开发方定位）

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
