#!al
# A non-builtin, non-PascalCase annotation name in parameter position is a
# guiding compile error (SPEC 3.3.4) -- the old parse-and-discard is gone.
function Copy(src : strng) {
  return src
}
