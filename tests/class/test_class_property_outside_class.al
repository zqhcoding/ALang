# property declarations outside a class body are a positioned guiding error;
# fused-form accesses (this.attr shapes) must still route through the
# accessors. (issue: class property accessors)
property loose {
    get { return 1 }
}
