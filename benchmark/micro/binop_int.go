package main

import "fmt"

func main() {
	n := 1000000
	a := 0
	b := 0
	c := 0
	d := 0
	e := 0
	for i := 0; i < n; i++ {
		a += i
		b -= i
		c += i * 2
		d += i % 7
		e += i / 3
	}
	fmt.Println(a + b + c + d + e)
}
