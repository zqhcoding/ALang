#!al
# Child fixture: runaway list growth so a parent run can observe the heap
# footprint ceiling.
xs = []
for i : range(2000000) {
  xs.append("payload-string-" + str(i))
}
