package main

import "fmt"

func computeFull(a, b, c int) int {
	return a + b + c
}

func compute(a int) int {
	return computeFull(a, 10, 20)
}

func main() {
	n := 1000000
	sum := 0
	for i := 0; i < n; i++ {
		sum += compute(i)
	}
	fmt.Println(sum)
}
