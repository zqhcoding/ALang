package main

import "fmt"

type Node struct {
	val  int
	peer *Node
}

func main() {
	n := 100000
	sum := 0
	for i := 0; i < n; i++ {
		a := &Node{val: i}
		b := &Node{val: i * 2}
		a.peer = b
		b.peer = a
		sum += a.val + b.val
		a.peer = nil
		b.peer = nil
	}
	fmt.Println(sum)
}
