#!al
import shared
import consumer
assert(shared.getCounter() == 0)
assert(consumer.doIncrement() == 1)
assert(shared.getCounter() == 1)
assert(consumer.doIncrement() == 2)
assert(consumer.readCounter() == 2)
assert(shared.getCounter() == 2)
