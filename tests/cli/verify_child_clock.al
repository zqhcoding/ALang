#!al
import time
import math
import fs
import sys

start = time.monotonicMs()
fs.writeFile(sys.argv[1] + ".ready", "1")
time.sleep(10)
end = time.monotonicMs()
vals = []
for i : range(3) {
    vals.append(str(math.random()))
}
fs.writeFile(sys.argv[1], str(start) + ":" + str(end) + ":" + str(time.timeMs()) + ":" + vals.join(","))
