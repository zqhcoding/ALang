#!al
# RC: loop allocation — slots overwritten each iteration
# RC must free the previous value when a slot is reassigned

i = 0
while i < 100000 {
  a = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10,
       11, 12, 13, 14, 15, 16, 17, 18, 19, 20]
  b = {"k1": 1, "k2": 2, "k3": 3, "k4": 4, "k5": 5,
       "k6": 6, "k7": 7, "k8": 8, "k9": 9, "k10": 10}
  c = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10}
  d = "a fairly long string that allocates heap memory"
  # a,b,c,d are overwritten next iteration — RC must free previous values
  i = i + 1
}
<: "done\n"
