package main

import "fmt"

func main() {
	n := 1000000
	sum := 0
	for i := 0; i < n; i++ {
		if i%2 == 0 {
			sum += 1
		} else {
			if i%3 == 0 {
				sum += 2
			} else {
				sum += 3
			}
		}
	}
	fmt.Println(sum)
}
