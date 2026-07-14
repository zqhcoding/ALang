package main

import (
	"fmt"
	"strconv"
)

func main() {
	n := 1000000
	sum := 0
	for i := 0; i < n; i++ {
		s := strconv.Itoa(i)
		sum += len(s)
	}
	fmt.Println(sum)
}
