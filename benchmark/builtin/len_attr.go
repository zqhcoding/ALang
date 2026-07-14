package main

import "fmt"

func main() {
	arr := []int{1, 2, 3, 4, 5}
	s := "hello world"
	n := 1000000
	sum := 0
	alen := len(arr)
	slen := len(s)
	for i := 0; i < n; i++ {
		sum += alen
		sum += slen
	}
	fmt.Println(sum)
}
