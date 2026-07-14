package main

import "fmt"

func add(a, b int) int {
	return a + b
}

func multiply(a, b int) int {
	return a * b
}

func main() {
	n := 1000000
	sum := 0
	for i := 0; i < n; i++ {
		sum += add(i, i+1)
		sum += multiply(i, 2)
	}
	fmt.Println(sum)
}
