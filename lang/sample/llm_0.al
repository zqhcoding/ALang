#!al

# llm_0.al - minimal tensor graph demo (requires a RUN_TENSOR build:
# `bash build.sh -r`). Default builds raise "tensor graph runtime is
# disabled in this build".

graph net(x, y) {
    z = ops.matmul(x, y)
    return ops.add(z, z)
}

function main() {
    return net([2], [3])
}

<: "net:\n"
<: main()
<: '\n'
