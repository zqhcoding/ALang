#!al
import time
t = time.time()
assert(type(t).name == "float")
assert(t > 0)
ns = time.timeNs()
assert(type(ns).name == "int")
assert(ns > 0)
c = time.clock()
assert(type(c).name == "float")
assert(c >= 0)
