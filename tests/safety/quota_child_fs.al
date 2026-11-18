#!al
# Child fixture: one oversize fs write so a parent run can observe the
# per-call write-size quota.
import fs

content = ""
for i : range(200) {
  content += "B"
}
fs.writeFile("quota_out_tmp.txt", content)
