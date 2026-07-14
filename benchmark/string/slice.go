package main

import (
	"fmt"
	"strings"
)

func main() {
	n := 1000
	part := "abcdefghij"
	s := strings.Repeat(part, n)
	totalLen := len(s)
	sliceLen := (totalLen + 1) / 2
	result := make([]byte, sliceLen)
	for i, j := 0, 0; i < totalLen; i += 2 {
		result[j] = s[i]
		j++
	}
	fmt.Println(len(result))
}
