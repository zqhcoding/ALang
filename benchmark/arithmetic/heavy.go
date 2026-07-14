package main

import "fmt"

func main() {
	n := 500
	result := 0.0
	for i := 0; i < n; i++ {
		for j := 0; j < n; j++ {
			result += float64(i*j) / float64(i+j+1)
		}
	}
	fmt.Printf("%.15f\n", result)
}
