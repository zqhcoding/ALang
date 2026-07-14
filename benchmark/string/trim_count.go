package main

import (
	"fmt"
	"strings"
)

func main() {
	s := "   hello world hello world hello   "
	n := 1000000
	sum := 0
	trimmed := strings.TrimSpace(s)
	for i := 0; i < n; i++ {
		sum += len(trimmed)
		sum += strings.Count(s, "hello")
	}
	fmt.Println(sum)
}
