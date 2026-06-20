#!al
import helper
assert(helper.value == 42)
helper.value = 99
assert(helper.value == 99)
helper.name = "modified"
assert(helper.name == "modified")
