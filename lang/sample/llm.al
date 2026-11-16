#!al

# llm.al - tensor graph demo (requires a RUN_TENSOR build: `bash build.sh -r`).
# Default builds raise "tensor graph runtime is disabled in this build".

graph net(x, y) {
    z = ops.matmul(x, y)
    z = ops.norm(z)
    z = ops.gelu(z)
    z = ops.softmax(z)
    return ops.add(ops.add(x, y), z)
}

function main() {
    x = tensor(2)
    y = tensor(3)
    net(x, y)
    b = net(x, y)
    return b
}

<: main() <: '\n'
