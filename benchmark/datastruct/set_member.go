package main

import "fmt"

func main() {
	s := make(map[int]struct{}, 1000)
	for i := 0; i < 1000; i++ {
		s[i] = struct{}{}
	}
	n := 10000
	sum := 0
	for i := 0; i < n; i++ {
		for j := 0; j < 1000; j++ {
			if _, ok := s[j]; ok {
				sum++
			}
		}
	}
	fmt.Println(sum)
}
