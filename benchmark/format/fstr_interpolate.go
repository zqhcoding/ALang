package main

import "fmt"

func main() {
	n := 100000
	sum := 0
	for i := 0; i < n; i++ {
		s := fmt.Sprintf("val=%d, dbl=%d, half=%d", i, i*2, i/2)
		sum += len(s)
	}
	fmt.Println(sum)
}
