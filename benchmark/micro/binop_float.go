package main

import "fmt"

func main() {
	n := 1000000
	var a, b, c, d float64
	for i := 0; i < n; i++ {
		a += 1.5
		b -= 0.5
		c += 2.0 * 3.14
		d += float64(i) / 3.0
	}
	fmt.Printf("%.6f\n", a+b+c+d)
}
