package main

import "fmt"

func main() {
	n := 10000
	sum := 0
	for i := 0; i < n; i++ {
		for j := 0; j < 100; j++ {
			sum += j
		}
	}
	fmt.Println(sum)
}
