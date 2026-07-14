package main

import "fmt"

func main() {
	s := "abcdefghijklmnopqrstuvwxyz"
	n := 1000000
	sum := 0
	for i := 0; i < n; i++ {
		for j := 0; j < len(s); j++ {
			c := s[j]
			if c == 'a' {
				sum += 1
			} else {
				sum += 2
			}
		}
	}
	fmt.Println(sum)
}
