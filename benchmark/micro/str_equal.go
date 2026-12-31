package main

import "fmt"

func main() {
	n := 1000000
	s := "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ab"
	tag := "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ab"
	hits := 0
	for i := 0; i < n; i++ {
		if s == tag {
			hits++
		}
	}
	fmt.Println(hits)
}
