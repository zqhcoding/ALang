package main

import "fmt"

type Cell struct{}

func cellName(c *Cell) string {
	return "Cell"
}

func main() {
	n := 1000000
	obj := Cell{}
	hits := 0
	for i := 0; i < n; i++ {
		t := cellName(&obj)
		if t == "Cell" {
			hits++
		}
	}
	fmt.Println(hits)
}
