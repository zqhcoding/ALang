# Middle layer of the 3-module inheritance chain coverage: CovTop subclasses
# CovMiddle, which is defined in another module (class_inherit_container_init_cov_lib.al).
# CovMiddle's class code already contains init segments copied from CovBase at
# its own compile time, so subclassing it exercises re-copying a previously
# copied (and remapped) segment.

import class_inherit_container_init_cov_lib.CovMiddle as CovMiddle

class CovTop(CovMiddle) {
    function ChainTotal() {
        return this.Total() + 1
    }
}
