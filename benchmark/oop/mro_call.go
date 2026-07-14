package main

import "fmt"

type A struct {
	dummy int
}

type B struct {
	dummy int
}

type C struct {
	a A
	b B
}

func (c *C) aCommon() int    { return 1 }
func (c *C) aOnlyA() int     { return 10 }
func (c *C) bOnlyB() int     { return 20 }
func (c *C) cOwnMethod() int { return 100 }

func main() {
	c := C{A{0}, B{0}}
	n := 1000000
	sum := 0
	for i := 0; i < n; i++ {
		sum += c.aCommon() + c.aOnlyA() + c.bOnlyB() + c.cOwnMethod()
	}
	fmt.Println(sum)
}
