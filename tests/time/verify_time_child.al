#!al
import time
import fs
import sys
fs.writeFile(sys.argv[1] + ".ready", "1")
a = time.timeMs()
m0 = time.monotonicMs()
time.sleep(5)
m1 = time.monotonicMs()
b = time.timeMs()
fs.writeFile(sys.argv[1], str(a) + ":" + str(b) + ":" + str(m0) + ":" + str(m1))
