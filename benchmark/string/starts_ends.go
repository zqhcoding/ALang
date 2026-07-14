package main

import (
	"fmt"
	"strings"
)

func main() {
	s := "hello world foo bar baz"
	n := 1000000
	sum := 0
	for i := 0; i < n; i++ {
		if strings.HasPrefix(s, "hello") {
			sum += 1
		}
		if strings.HasSuffix(s, "baz") {
			sum += 2
		}
	}
	fmt.Println(sum)
}
