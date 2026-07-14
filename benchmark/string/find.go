package main

import (
	"fmt"
	"strings"
)

func main() {
	n := 10000
	s := strings.Repeat("a", n) + "xyz"
	pos := strings.Index(s, "xyz")
	fmt.Println(pos)
}
