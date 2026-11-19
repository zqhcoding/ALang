#!al
import fs

content = ""
for i : range(200) {
  content += "B"
}
fs.writeFile("quota_out_tmp.txt", content)
