# Test: String methods
# Covers: upper, lower, trim, find, rfind, contains, startsWith, endsWith,
#         replace, split, repeat, reverse, count, strip, rStrip, slice, len

# ===== upper / lower =====
s = "Hello World"
<: s.upper()     # "HELLO WORLD"
<: s.lower()     # "hello world"
s2 = "ABC"
<: s2.lower()    # "abc"
s3 = "xyz"
<: s3.upper()    # "XYZ"
s4 = ""
<: s4.upper()    # ""
<: s4.lower()    # ""

# ===== trim (strip whitespace) =====
t1 = "  hello  "
<: t1.trim()     # "hello"
t2 = "\t\nhello\n\t"
<: t2.trim()     # "hello"
t3 = "  "
<: t3.trim()      # ""
t4 = "hello"
<: t4.trim()      # "hello"

# ===== find / rfind =====
f1 = "hello world"
<: f1.find("world")  # 6
<: f1.find("hello")  # 0
<: f1.find("xyz")    # -1
f2 = "hello hello"
<: f2.rfind("hello") # 6
f3 = "hello"
<: f3.rfind("xyz")   # -1
f4 = "abcabc"
<: f4.find("abc")    # 0
<: f4.rfind("abc")   # 3

# ===== contains =====
c1 = "hello world"
<: c1.contains("world")  # true
<: c1.contains("xyz")    # false
c2 = "hello"
<: c2.contains("ell")    # true

# ===== startsWith / endsWith =====
sw1 = "hello world"
<: sw1.startsWith("hello")  # true
<: sw1.startsWith("world")  # false
<: sw1.endsWith("world")    # true
<: sw1.endsWith("hello")    # false
sw2 = "hello"
<: sw2.startsWith("hel")    # true
<: sw2.endsWith("llo")      # true
sw3 = ""
<: sw3.startsWith("x")     # false

# ===== replace =====
r1 = "hello world"
<: r1.replace("world", "earth")  # "hello earth"
r2 = "aaa"
<: r2.replace("a", "b")          # "bbb"
r3 = "hello"
<: r3.replace("xyz", "abc")      # "hello"
r4 = "aabbaabb"
<: r4.replace("aa", "xx")        # "xxbbxxbb"

# ===== split =====
sp1 = "hello world"
result = sp1.split(" ")
<: result[0]  # "hello"
<: result[1]  # "world"
<: result.len # 2

sp2 = "a,b,c"
result2 = sp2.split(",")
<: result2[0]  # "a"
<: result2[1]  # "b"
<: result2[2]  # "c"
<: result2.len # 3

sp3 = "abc"
result3 = sp3.split("")
<: result3[0]  # "a"
<: result3[1]  # "b"
<: result3[2]  # "c"
<: result3.len # 3

# ===== repeat =====
rp1 = "ab"
<: rp1.repeat(3)   # "ababab"
rp2 = "x"
<: rp2.repeat(5)   # "xxxxx"
rp3 = ""
<: rp3.repeat(10)  # ""
rp4 = "hello"
<: rp4.repeat(0)   # ""

# ===== reverse =====
rv1 = "hello"
<: rv1.reverse()  # "olleh"
rv2 = "abc"
<: rv2.reverse()  # "cba"
rv3 = ""
<: rv3.reverse()  # ""
rv4 = "a"
<: rv4.reverse()  # "a"

# ===== count =====
cnt1 = "hello world"
<: cnt1.count("l")    # 3
cnt2 = "aaa"
<: cnt2.count("a")    # 3
cnt3 = "abcabc"
<: cnt3.count("abc")  # 2
cnt4 = "hello"
<: cnt4.count("xyz")  # 0
cnt5 = "aabbaabb"
<: cnt5.count("aa")   # 2

# ===== strip / rstrip (prefix/suffix removal) =====
st1 = "hello.py"
<: st1.strip("hello.")  # "py"
<: st1.rstrip(".py")    # "hello"
st2 = "prefix_name"
<: st2.strip("prefix_") # "name"
st3 = "name_suffix"
<: st3.rstrip("_suffix") # "name"
st4 = "hello"
<: st4.strip("xyz")  # "hello"
<: st4.rstrip("xyz") # "hello"

# ===== slice (method syntax) =====
sl1 = "hello world"
<: sl1.slice(0, 5)   # "hello"
<: sl1.slice(6)      # "world"
sl2 = "hello"
<: sl2.slice(1, 3)   # "el"

# ===== len (existing attribute) =====
l0 = "hello"
<: l0.len    # 5
l0b = ""
<: l0b.len   # 0
l1 = "hello world"
<: l1.len    # 11

# ===== string subscript (single char) =====
sub1 = "hello"
<: sub1[0]   # "h"
<: sub1[1]   # "e"
<: sub1[4]   # "o"
<: sub1[-1]  # "o"
<: sub1[-2]  # "l"

# ===== Chained operations =====
ch1 = "  Hello World  "
<: ch1.trim().lower()  # "hello world"
ch2 = "hello world"
<: ch2.split(" ")[0].upper()  # "HELLO"
ch3 = "abcabc"
<: ch3.replace("abc", "xy").upper() # "XYXY"

# ===== Edge cases =====
ec1 = ""
<: ec1.find("x")       # -1
<: ec1.contains("x")   # false
ec2 = ""
result4 = ec2.split(",")
<: result4.len          # 1