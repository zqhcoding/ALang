package main

import "fmt"

func main() {
	n := 1000000
	s := "hello world this is a non-empty test string"
	count := 0
	for i := 0; i < n; i++ {
		if len(s) > 0 {
			count++
		}
	}
	fmt.Println(count)
}
