# cross_session_super_call -- 类限定父类调用的探针目录
#
# 这里保存围绕"子类与父类同名时的类限定父类调用（Parent.method()）"的探针。
# 本目录下的探针形状都不触发缺陷，保留它们作为对照。可以复现缺陷的守卫在
# tests/class/cross_module_import/test_class_super_call_same_name_parent.al，
# 缺陷记录在 reviews/issues/issue_551_cross_session_class_binding_super_call_20261222.md。
#
# 这些探针不触发的原因相同：子类所在的模块先于父类所在的模块加载，按类名
# 取到的"最近加载的类"是父类，调用正确。
#
# entries/first.al 与 entries/second.al（模块在 mods/）：异名链
# Grand -> Base -> Mid。会话 1 编译并缓存该链与兄弟子类 Sib，会话 2 定义
# 新子类 Sub(Mid) 并做类限定调用。两个入口共用同一个入口目录缓存：
#
#   AL_MODULE_PATH=<本目录> al entries/first.al    # 输出 first: [Sib, Mid, Base, Grand]
#   AL_MODULE_PATH=<本目录> al entries/second.al   # 输出 second: [Sub, Mid, Base, Grand]
#
# namemod/ 是开发方提交的同名类探针，说明见 namemod/README.md。
