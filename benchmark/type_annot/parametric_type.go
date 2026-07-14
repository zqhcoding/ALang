package main

import "fmt"

func processList(items []int) int {
	sum := 0
	for _, v := range items {
		sum += v
	}
	return sum
}

func main() {
	arr := []int{1, 2, 3, 4, 5, 6, 7, 8, 9, 10}
	n := 1000000
	sum := 0
	for i := 0; i < n; i++ {
		sum += processList(arr)
	}
	fmt.Println(sum)
}
