# Test: Slice with step parameter
# Covers: [start:end:step], [::step], [start::step], [:end:step], [::-1]
#         step>1 forward, step<0 reverse, negative indices with step

# ===== Basic step forward =====
arr = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9]

# Step = 2
r1 = arr[::2]
<: r1.len     # 5
<: r1[0]      # 0
<: r1[1]      # 2
<: r1[2]      # 4
<: r1[3]      # 6
<: r1[4]      # 8

# Step = 3
r2 = arr[::3]
<: r2.len     # 4
<: r2[0]      # 0
<: r2[1]      # 3
<: r2[2]      # 6
<: r2[3]      # 9

# Start + step
r3 = arr[1::2]
<: r3.len     # 5
<: r3[0]      # 1
<: r3[1]      # 3
<: r3[2]      # 5
<: r3[3]      # 7
<: r3[4]      # 9

# Start + end + step
r4 = arr[2:8:2]
<: r4.len     # 3
<: r4[0]      # 2
<: r4[1]      # 4
<: r4[2]      # 6

# ===== Negative step (reverse) =====
r5 = arr[::-1]
<: r5.len     # 10
<: r5[0]      # 9
<: r5[1]      # 8
<: r5[9]      # 0

# Start + negative step
r6 = arr[8::-1]
<: r6.len     # 9
<: r6[0]      # 8
<: r6[8]      # 0

# End + negative step
r7 = arr[:2:-1]
<: r7.len     # 7
<: r7[0]      # 9
<: r7[1]      # 8
<: r7[2]      # 7
<: r7[6]      # 3

# ===== Step with negative indices =====
r8 = arr[-3::-1]
<: r8.len     # 8
<: r8[0]      # 7
<: r8[7]      # 0

# ===== String slice with step =====
s = "abcdefghij"
r9 = s[::2]
<: r9.len      # "acegi" length 5

r10 = s[::-1]
<: r10.len     # "jihgfedcba" length 10

r11 = s[1:7:2]
<: r11.len     # "bd%" length 3

# ===== Empty results =====
r12 = arr[5:2:1]
<: r12.len     # 0

r13 = arr[2:5:-1]
<: r13.len     # 0

# ===== Edge: single element =====
single = [42]
<: single[::-1].len   # 1
<: single[0:1:1].len  # 1