#!al
# Child fixture: write a file so a gated parent run can observe the
# fs.write capability decision on this exact operation.
import fs

fs.writeFile("safety_out_tmp.txt", "hello")
print("WROTE")
