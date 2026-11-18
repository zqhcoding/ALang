#!al
# Reading a misspelled attribute whose spelling is a transposition of a
# declared one produces a did-you-mean guiding error.
class Rect {
  width = 0
}

Rect().widht
