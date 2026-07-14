package main

import "fmt"

type Pair struct {
	first  int
	second int
}

func pairReturn(a, b int) Pair {
	return Pair{a, b}
}

func main() {
	n := 1000000
	sum := 0
	for i := 0; i < n; i++ {
		p := pairReturn(i, i+1)
		sum += p.first + p.second
	}
	fmt.Println(sum)
}
