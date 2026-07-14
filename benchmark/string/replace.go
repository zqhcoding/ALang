package main

import (
	"fmt"
	"strings"
)

func main() {
	n := 5000
	s := strings.Repeat("ab", n)
	result := strings.ReplaceAll(s, "a", "aa")
	fmt.Println(len(result))
}
