package main

import (
	"fmt"
	"strings"
)

func main() {
	n := 1000
	part := "abcdefghij"
	s := strings.Repeat(part, n)
	runes := []rune(s)
	for i := 0; i < len(runes)/2; i++ {
		j := len(runes) - 1 - i
		runes[i], runes[j] = runes[j], runes[i]
	}
	fmt.Println(len(string(runes)))
}
