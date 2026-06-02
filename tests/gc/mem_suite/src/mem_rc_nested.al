#!al
# RC: nested function return chain
# Allocates objects in inner functions, returns through chain
# RC must keep objects alive through returns and free after final use

function make_list(size) {
  lst = []
  j = 0
  while j < size {
    lst = lst + [j]
    j = j + 1
  }
  return lst
}

function process_list(lst) {
  result = []
  j = 0
  while j < lst.len {
    result = result + [lst[j] * 2]
    j = j + 1
  }
  return result
}

function chain(size) {
  a = make_list(size)
  b = process_list(a)
  return b
}

i = 0
while i < 2000 {
  result = chain(50)
  # result goes out of scope — RC frees the whole chain
  i = i + 1
}
<: "done\n"
