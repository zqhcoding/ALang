package main

import "fmt"

func main() {
	arr := make([]int, 1000)
	for i := 0; i < 1000; i++ {
		arr[i] = i
	}
	n := 1000
	sum := 0
	for i := 0; i < n; i++ {
		for j := 0; j < 1000; j++ {
			sum += arr[j]
		}
	}
	fmt.Println(sum)
}
