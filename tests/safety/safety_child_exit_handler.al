#!al
# Child fixture: a main program plus an exit handler with an endless loop so
# a gated parent run can observe the exit-handler wall-clock cap.
import signal

registerExitHandler(function() {
  x = 0
  while true {
    x = x + 1
  }
})
print("MAIN-DONE")
