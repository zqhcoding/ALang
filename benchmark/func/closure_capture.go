package main

import "fmt"

func makeAdder(n int) func(int) int {
	return func(x int) int {
		return x + n
	}
}

func main() {
	add5 := makeAdder(5)
	add10 := makeAdder(10)
	add20 := makeAdder(20)
	n := 1000000
	sum := 0
	for i := 0; i < n; i++ {
		sum += add5(i) + add10(i) + add20(i)
	}
	fmt.Println(sum)
}
