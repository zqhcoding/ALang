#!al
# Child fixture: one fs write so a gated parent run can observe the
# fs.write capability decision on this exact operation.
import fs

fs.writeFile("gate_out_tmp.txt", "hello")
print("WROTE")
