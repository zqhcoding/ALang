import shared/helper as h1
import x/../shared/helper as h2
<: h1.label
<: h2.label
<: "same=" + str(h1 == h2)
<: "\n"
