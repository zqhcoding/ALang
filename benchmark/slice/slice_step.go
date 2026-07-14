package main

import "fmt"

func main() {
	s := "abcdefghijklmnopqrstuvwxyz"
	n := 1000000
	sum := 0
	for i := 0; i < n; i++ {
		var sub []byte
		for j := 0; j < len(s); j += 2 {
			sub = append(sub, s[j])
		}
		sum += len(sub)
	}
	fmt.Println(sum)
}
