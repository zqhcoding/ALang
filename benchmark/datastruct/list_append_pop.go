package main

import "fmt"

func main() {
	n := 100000
	sum := 0
	for i := 0; i < n; i++ {
		arr := make([]int, 0, 100)
		for j := 0; j < 100; j++ {
			arr = append(arr, j)
		}
		for len(arr) > 0 {
			last := len(arr) - 1
			sum += arr[last]
			arr = arr[:last]
		}
	}
	fmt.Println(sum)
}
