#!al
# Guard: a line indented deeper than the current block with no block
# opener before it is a diagnostic - the extra indent used to register
# nothing and the statement silently joined the current block.
function outer():
  a = 1
  function inner():
    b = 2
      c = 3
    print(c)
  return a
print(outer())
