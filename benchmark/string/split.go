package main

import (
	"fmt"
	"strings"
)

func main() {
	n := 5000
	s := strings.Repeat("a,", n) + "a"
	parts := strings.Split(s, ",")
	fmt.Println(len(parts))
}
