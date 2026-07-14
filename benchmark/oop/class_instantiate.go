package main

import "fmt"

func main() {
	n := 1000000
	sum := 0
	for i := 0; i < n; i++ {
		p := struct {
			x int
			y int
		}{i, i + 1}
		sum += p.x + p.y
	}
	fmt.Println(sum)
}
