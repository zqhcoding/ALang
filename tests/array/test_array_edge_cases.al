# SPEC §12.3.5: array edge cases - matmul shapes, broadcasting, reshape, det
import array

# Test 1: matmul 1D @ 1D returns scalar float (not ndarray)
v1 = array.ndarray([1, 2, 3])
v2 = array.ndarray([4, 5, 6])
result = v1.matmul(v2)
assert(type(result).name == "float", "1D@1D should return float scalar, got: " + type(result).name)
assert(result == 32.0, "dot([1,2,3],[4,5,6]) should be 32, got: " + str(result))

# Test 2: matmul 2D @ 2D returns 2D ndarray
m1 = array.ndarray([[1, 2], [3, 4]])
m2 = array.ndarray([[5, 6], [7, 8]])
result = m1.matmul(m2)
assert(type(result).name != "float", "2D@2D should return ndarray")
assert(result.shape[0] == 2)
assert(result.shape[1] == 2)
# [1*5+2*7, 1*6+2*8] = [19, 22]
# [3*5+4*7, 3*6+4*8] = [43, 50]
assert(result.toList()[0][0] == 19.0)
assert(result.toList()[1][1] == 50.0)

# Test 3: matmul shape mismatch throws ValueError
a = array.ndarray([[1, 2, 3], [4, 5, 6]])  # 2x3
b = array.ndarray([[1, 2]])                 # 1x2
try {
  a.matmul(b)  # inner dims 3 vs 1 mismatch
  assert(false, "matmul shape mismatch should throw ValueError")
} catch e : ValueError {
  # expected
} catch e {
  assert(false, "should throw ValueError, got: " + type(e).name)
}

# Test 4: dot is alias for matmul
assert(v1.dot(v2) == 32.0)

# Test 5: transpose 2D
m = array.ndarray([[1, 2, 3], [4, 5, 6]])  # 2x3
t = m.transpose()
assert(t.shape[0] == 3, "transposed shape[0] should be 3")
assert(t.shape[1] == 2, "transposed shape[1] should be 2")
assert(t.toList()[0][0] == 1.0)
assert(t.toList()[0][1] == 4.0)  # was [1][0]

# Test 6: det of 2x2
m = array.ndarray([[4, 7], [2, 6]])
assert(m.det() == 10.0, "det([[4,7],[2,6]]) should be 10, got: " + str(m.det()))
# Test 7: det of singular returns 0.0 (not throw)
m = array.ndarray([[1, 2], [2, 4]])
assert(m.det() == 0.0)

# Test 8: inverse of non-singular
m = array.ndarray([[4, 7], [2, 6]])
inv = m.inverse()
# m * inv should be identity
product = m.matmul(inv)
assert(abs(product.at(0, 0) - 1.0) < 0.001, "m*inv[0][0] should be ~1, got: " + str(product.at(0, 0)))
assert(abs(product.at(1, 1) - 1.0) < 0.001)

# Test 9: broadcasting - scalar
a = array.ndarray([[1, 2], [3, 4]])
result = a.add(10)
assert(result.at(0, 0) == 11.0)
assert(result.at(1, 1) == 14.0)

# Test 10: broadcasting - row vector
a = array.ndarray([[1, 2, 3], [4, 5, 6]])  # 2x3
v = array.ndarray([10, 20, 30])              # 3
result = a.add(v)  # row broadcast
assert(result.at(0, 0) == 11.0)
assert(result.at(0, 2) == 33.0)
assert(result.at(1, 0) == 14.0)

# Test 11: reshape with -1 auto-inference
a = array.arange(6)
m = a.reshape(-1, 2)  # auto: 3x2
assert(m.shape[0] == 3)
assert(m.shape[1] == 2)

m = a.reshape(2, -1)  # auto: 2x3
assert(m.shape[0] == 2)
assert(m.shape[1] == 3)

# Test 12: reshape both -1 throws ValueError
try {
  a.reshape(-1, -1)
  assert(false, "reshape(-1,-1) should throw ValueError")
} catch e : ValueError {
  # expected
} catch e {
  assert(false, "should throw ValueError, got: " + type(e).name)
}

# Test 13: reshape size mismatch throws ValueError
try {
  array.arange(5).reshape(2, 3)  # 5 != 6
  assert(false, "reshape(2,3) on 5 elements should throw ValueError")
} catch e : ValueError {
  # expected
} catch e {
  assert(false, "should throw ValueError, got: " + type(e).name)
}

# Test 14: sum/mean/max/min
a = array.ndarray([[1, 2], [3, 4]])
assert(a.sum() == 10.0)
assert(a.mean() == 2.5)
assert(a.max() == 4.0)
assert(a.min() == 1.0)

# Test 15: abs and sqrt element-wise
a = array.ndarray([-1, -4, 9])
assert(a.abs().toList()[0] == 1.0)
assert(a.abs().toList()[1] == 4.0)
assert(a.sqrt().toList()[2] == 3.0)  # sqrt(9) = 3

print("test_array_edge_cases: all tests passed")
