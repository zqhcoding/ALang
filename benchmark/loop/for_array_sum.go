package main

import "fmt"

func main() {
	arr := []int{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20}
	n := 100000
	total := 0
	alen := len(arr)
	for i := 0; i < n; i++ {
		s := 0
		for j := 0; j < alen; j++ {
			s += arr[j]
		}
		total += s
	}
	fmt.Println(total)
}
