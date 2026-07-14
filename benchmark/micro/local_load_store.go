package main

import "fmt"

func main() {
	n := 1000000
	a := 1
	b := 2
	c := 3
	d := 4
	e := 5
	for i := 0; i < n; i++ {
		t := a
		a = b
		b = c
		c = d
		d = e
		e = t
	}
	fmt.Println(a + b + c + d + e)
}
