#!al
# Guard: four identical quotes = triple-quote comment start
# plus one stray quote -> the comment never closes -> unclosed-comment error.
x = """"
<: "unreachable"
