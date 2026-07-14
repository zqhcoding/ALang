package main

import "fmt"

func main() {
	n := 100000
	sum := 0
	for i := 0; i < n; i++ {
		m := make(map[int]int, 100)
		for j := 0; j < 100; j++ {
			m[j] = j * 2
		}
		for j := 0; j < 100; j++ {
			sum += m[j]
		}
	}
	fmt.Println(sum)
}
