package main

import "fmt"

type Node struct {
	val  int
	next *Node
}

func main() {
	n := 1000000
	sum := 0
	for i := 0; i < n; i++ {
		node := &Node{val: i, next: nil}
		sum += node.val
	}
	fmt.Println(sum)
}
