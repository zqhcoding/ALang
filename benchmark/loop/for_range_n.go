package main

import "fmt"

func main() {
	n := 10000
	sum := 0
	for i := 0; i < n; i++ {
		sum += i
	}
	fmt.Println(sum)
}
