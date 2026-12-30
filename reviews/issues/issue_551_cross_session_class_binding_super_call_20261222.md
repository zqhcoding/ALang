# Issue #551: [类/高] 类限定父类调用按类名取最近加载的类，子类与父类同名时绑定到子类自身的覆写并无限递归

- 类别：类（类限定父类调用的目标类解析，编译器与虚拟机）
- 风险：高（子类与另一个模块里的父类同名并覆写被调方法时，`Parent.Method()` 是否执行父类方法取决于模块加载顺序；命中时无限递归，进程以 RuntimeError 退出）
- 日期：2026-12-22
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-23 修复已落库，等待审计方验收）

## 现象（实测，macOS arm64，部署版 `output/bin/al`）

最小程序由三个文件组成。子类与父类同名，并在覆写的方法里用类限定调用访问父类的方法：

```al
# mods/base.al
class Panel {
    function Name() {
        return "base"
    }
}

# mods/child.al
import base.Panel as BasePanel

class Panel(BasePanel) {
    function Name() {
        return "child:" + BasePanel.Name()
    }
}

# main.al
import mods/base
import mods/child

c = child.Panel()
<: c.Name() + "\n"
```

同一条命令 `al main.al` 连续执行两次，结果不同：

- 第 1 次运行（没有任何 `.alc` 缓存）输出 `child:base`，符合 SPEC §7.9.4。
- 第 2 次运行（入口文件的字节码缓存已经存在）以 RuntimeError 退出：

```text
[AL3001] <scratch>/mods/child.al:5:27: RuntimeError: maximum recursion depth exceeded (limit 10000)
            return "child:" + BasePanel.Name()
Stack trace (most recent call first):
  at Panel::Name (<scratch>/mods/child.al:5)
  at Panel::Name (<scratch>/mods/child.al:5)
  ...（其余帧相同）
```

`BasePanel.Name()` 应当执行 `mods/base.al` 里的 `Name`。实际执行的是 `mods/child.al` 自己的覆写，于是方法调用自身，直到递归上限。

类限定父类调用的两种写法都受影响：别名形式 `BasePanel.Name()`，以及命名空间形式 `base.Panel.Name()`（写成 `import base` 加 `import base.Panel as BasePanel`，因为继承列表不接受带点的基类名）。两种写法分别单独放入上述最小程序，第 2 次运行都在各自调用的位置无限递归。

出错需要同时满足三个条件：

- 子类与父类同名。子类不覆写被调用的方法时，目标类解析到子类后，方法表里找到的是继承来的父类方法，调用仍然正确（实测第 2 次运行输出 `child:base`）。
- 子类覆写了被调用的方法。
- 子类所在的模块比父类所在的模块后加载。模块只有这两个时，入口从源码编译的第 1 次运行总是先加载子类模块：换用 22 组不同的模块名，第 1 次运行都输出 `child:base`。

## 复现测试用例

`tests/class/cross_module_import/test_class_super_call_same_name_parent.al`，当前失败。

守卫把同样的三个文件写到测试目录下的临时目录，其中父类提供 `Alias` 与 `Namespace` 两个方法，子类分别用别名形式和命名空间形式调用它们。守卫用部署版解释器把入口文件运行两次，断言两次运行中两种调用形式都输出 `child:base`。当前第 1 次运行通过，第 2 次运行断言失败：

```text
AssertionError: cached-entry run: expected both call forms to print child:base, got:
[AL3001] <scratch>/mods/child.al:6:27: RuntimeError: maximum recursion depth exceeded (limit 10000)
  at Panel::Alias (<scratch>/mods/child.al:6)
```

`bash tests/run.sh --test class/cross_module_import/test_class_super_call_same_name_parent.al` 的 3 轮全部失败，失败原因相同。

## 实测证据

模块代码进入虚拟机全局代码表的先后，两次运行相反。打开 `AL_LOG_MODULES=core:debug` 日志，`LoadModuleCodes` 行打印每个模块的起始下标：

| 运行 | `mods/child` 起始下标 | `mods/base` 起始下标 | 结果 |
|---|---|---|---|
| 第 1 次，入口从源码编译 | 1 | 4 | `child:base` |
| 第 2 次，入口从缓存加载 | 4 | 1 | 无限递归 |

## SPEC 引用

- SPEC §7.9.4 父类方法调用（`SPEC_zh.md` 第 3705 行，`SPEC_en.md` 第 3680 行）：使用显式父类名调用特定父类的方法，调用时 `this` 仍指向当前对象。
- SPEC §7.9.5 属性和方法覆盖：子类覆写方法后，`Base.BaseMethod()` 显式调用的是父类的方法。
- SPEC §13.1.12 跨模块类实例化：类符号可以直接导入，也可以用别名导入。

SPEC 没有要求不同模块里的类名互不相同，也没有规定类限定父类调用按类名解析。

## 源码证据

1. 编译器只保留类名。`lang/c/compiler/expr_call.cc:413` 把导入别名经 `aliasToClass_` 换成被导入类的定义名。`lang/c/compiler/expr_containers.cc:490-553` 的 `EmitParentClassMethodCall` 把这个类名作为目标的唯一标识写入常量池（第 518 行），发出 `Inst_CallMethodExplicit`（第 545 行与第 598 行）。import 语句里已知的定义模块没有进入这条指令。
2. 虚拟机按类名取最近加载的类。`lang/c/vm/core/ops/call.cc:4178` 调用 `FindClassCodeIndex(targetClassName)`。`lang/c/vm/core/eval.cc:1185-1194` 从 `codes_` 末尾向前扫描，返回第一个同名的 `CodeClass`。子类所在的模块后加载时，扫描命中的是子类，随后第 4190 行在子类的方法表里找到覆写方法。
3. 模块代码的加载顺序不固定。入口从源码编译时，`lang/c/vm/core/import.cc:677-697` 的 `PreLoadModules` 遍历编译器的模块表（`lang/c/compiler/compiler.h:1305`，类型是 `std::unordered_map`；形参类型见 `lang/c/vm/vm.h:448`），顺序是哈希表的迭代顺序。入口从字节码缓存加载时，`lang/c/vm/core/import.cc:65-269` 的 `InstImportModule` 在 import 语句执行到时才加载模块，顺序是 import 语句的书写顺序。

## 根因

类限定父类调用的目标类在运行期只按类名解析，并取最近加载的同名类。一个程序里可以有两个同名的类，此时解析结果随模块加载顺序变化。子类与父类同名且子类后加载时，`Parent.Method()` 解析到子类自身，执行的是子类的覆写。

## 修复方向（供参考）

显式父类调用的目标应当由定义模块和类名共同确定。编译器在处理 import 语句时已经知道被导入类的定义模块，可以把它随 `Inst_CallMethodExplicit` 的目标一起写入；运行期先在模块对应的代码区间内查找类，同模块的类与函数内定义的局部类再退回现有的按类名扫描。修复后本单的守卫应当通过，`tests/class/cross_module_import/` 下现有的父类调用守卫应当保持通过。

## 复现命令

```sh
# 守卫（推荐）
cd <checkout>
rm -rf tests/class/cross_module_import/.alc
bash tests/run.sh --test class/cross_module_import/test_class_super_call_same_name_parent.al

# 手工最小复现：把"现象"一节的三个文件写到 <scratch>，连续运行两次
cd <scratch>
rm -rf .alc mods/.alc
<checkout>/output/bin/al main.al    # 输出 child:base
<checkout>/output/bin/al main.al    # RuntimeError: maximum recursion depth exceeded
```

## 核对记录

- 2026-12-22 首次提交本单时，把原因写成“跨进程复用缓存时类身份编号错位”。这个说法没有实测依据。随单提交的探针（`tests/cache/cross_session_super_call/` 的 `entries/first.al`、`entries/second.al`）没有触发缺陷。
- 2026-12-23 开发方核对绑定机制：类限定调用编译为 `Inst_CallMethodExplicit`，操作数是目标类名与方法名字符串，运行期按类名解析，绑定路径上没有类身份编号。身份编号假设因此不成立。开发方同时提交了同名类探针 `tests/cache/cross_session_super_call/namemod/`，单会话、两会话、反盐序列三种运行都输出正确。
- 2026-12-23 报告方补充：这些探针输出正确的原因是加载顺序。namemod 的 `victim.al` 只导入子类模块，父类模块经子类模块的 import 才加载。单会话运行与 poison 之后的运行里，子类模块的起始下标都是 1，父类模块都是 4，子类模块先于父类模块加载，按类名取到的是父类。先导入父类模块、并且入口从字节码缓存加载时，顺序反过来，缺陷触发。仓库内的守卫按这个顺序运行，当前失败。
- 开发方核对记录里“模块类走独立的模块代码数组与模块限定解析路径”的判断与源码不符。`lang/c/vm/core/import.cc:374-454` 的 `LoadModuleCodes` 把每个模块的代码追加进同一个 `codes_` 表，`FindClassCodeIndex` 扫描的就是这张表。守卫里的子类定义在模块中，同样递归。

## 2026-12-23 开发方修复记录

按报告方的根因与修复方向实施：显式父类调用的目标类由定义模块与类名共同确定。

- 编译器：`aliasToClass_` 之外新增 `aliasToClassModule_`（别名 → 定义模块规范名，与运行期
  模块注册表同键），五个别名登记点全部登记；别名形式（`BasePanel.Alias()`）从别名映射取
  模块，命名空间形式（`base.Panel.Namespace()`）从 `moduleAliasToName_` 解析的规范名取得。
  `EmitParentClassMethodCall` 在定义模块已知时把目标类常量写成 `模块名\x1f类名`（单元分隔符
  不可能出现在类名里）。
- 虚拟机：`CallMethodExplicit` 拆分限定键——先经新的 `FindClassInModuleRange`（按模块注册表
  基址到下一个注册模块基址的代码区间向后扫描，eval/exec 追加段只匹配 CodeClass 不干扰）
  在定义模块内解析；模块未知或类不在区间内时回退现有的裸名向后扫描（入口脚本类、函数内
  局部类的既有形态不变）。报错文案使用裸类名。
- 验收：报告方的守卫 `tests/class/cross_module_import/test_class_super_call_same_name_parent.al`
  由三轮全红转全绿；class + cache 两类目聚焦套件全绿（含 `tests/cache/cross_session_super_call/`
  的既有夹具）；namemod 探针三形态输出不变。

状态改为 tofix：修复已落库，等待审计方验收。
