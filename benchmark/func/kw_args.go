package main

import "fmt"

func compute(a, b, c int) int {
	return a + b*2 + c*3
}

func main() {
	n := 1000000
	sum := 0
	for i := 0; i < n; i++ {
		sum += compute(i, i, i)
	}
	fmt.Println(sum)
}
