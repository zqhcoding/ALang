#!al
# RC: nested function return chain
# Allocates objects in inner functions, returns through chain
# RC must keep objects alive through returns and free after final use

function MakeList(size) {
  lst = []
  j = 0
  while j < size {
    lst = lst + [j]
    j = j + 1
  }
  return lst
}

function ProcessList(lst) {
  result = []
  j = 0
  while j < lst.len {
    result = result + [lst[j] * 2]
    j = j + 1
  }
  return result
}

function Chain(size) {
  a = MakeList(size)
  b = ProcessList(a)
  return b
}

i = 0
while i < 2000 {
  result = Chain(50)
  # result goes out of scope — RC frees the whole chain
  i = i + 1
}
<: "done\n"
