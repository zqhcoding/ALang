#!al
# Fixture helper: a sibling module the scanner follows one level deep.
import fs

function Touch(path) {
  fs.writeFile(path, "x")
}
