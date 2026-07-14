package main

import (
	"fmt"
	"strings"
)

func main() {
	n := 10000
	s := strings.Repeat("a", n)
	result := strings.ToUpper(s)
	fmt.Println(len(result))
}
