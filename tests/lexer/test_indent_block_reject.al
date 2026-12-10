#!al
# The Python-style colon-indent block path is removed: SPEC states whitespace
# has no syntax meaning and braces delimit blocks. A colon after a function
# header is parsed as a return-type annotation; the indented body then fails
# with a positioned diagnostic instead of silently opening a block.
function outer():
  return 1
