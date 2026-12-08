import time
marks = []
marks.append("init")
function Visit(tag) {
    marks.append(tag)
    time.sleep(0.02)
    return len(marks)
}
# Hold the first initialization in flight across coroutine dispatches: the
# second import's in-flight wait only triggers while this body is still
# executing (the pre-fix bug pushed a second body frame in that window).
time.sleep(0.1)
