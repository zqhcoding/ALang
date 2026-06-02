#!al
# RC: string allocation — large strings created and released each iteration
# Strings are GC-managed (GcString*); RC should free them when no longer referenced

function build_big_string(n) {
  result = ""
  j = 0
  while j < n {
    result = result + "abcdefghij"
    j = j + 1
  }
  return result
}

i = 0
while i < 5000 {
  s1 = build_big_string(50)
  s2 = build_big_string(100)
  s3 = s1.upper()
  s4 = s2.lower()
  # s1,s2,s3,s4 go out of scope — RC frees all strings
  i = i + 1
}
<: "done\n"
