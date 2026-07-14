package main

import "fmt"

func main() {
	s := "abcdefghij"
	n := 1000000
	sum := 0
	slen := len(s)
	for i := 0; i < n; i++ {
		c := s[i%slen]
		if c == 'a' {
			sum += 1
		} else {
			sum += 2
		}
	}
	fmt.Println(sum)
}
