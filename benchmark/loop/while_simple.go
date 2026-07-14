package main

import "fmt"

func main() {
	n := 2000000
	sum := 0
	for i := 0; i < n; i++ {
		sum += i*2 - 1
	}
	fmt.Println(sum)
}
