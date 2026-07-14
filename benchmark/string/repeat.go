package main

import (
	"fmt"
	"strings"
)

func main() {
	result := strings.Repeat("abc", 5000)
	fmt.Println(len(result))
}
