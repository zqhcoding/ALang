#!al
# RC: function scope release
# Allocates objects inside a function, verifies RC frees them on return

function rc_release() {
  i = 0
  while i < 500 {
    # Allocate a mix of object types — each iteration creates then discards
    a = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10]
    b = [11, 12, 13, 14, 15, 16, 17, 18, 19, 20]
    c = {"k1": 1, "k2": 2, "k3": 3, "k4": 4, "k5": 5}
    d = {100, 200, 300, 400, 500}
    e = "allocation string " + str(i)
    # a,b,c,d,e go out of scope here — RC should free all
    i = i + 1
  }
}

outer = 0
while outer < 200 {
  rc_release()
  outer = outer + 1
}
<: "done\n"
