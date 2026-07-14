package main

import "fmt"

type BaseInterface interface {
	foo() int
	bar() int
	baz() int
}

type Base struct{}

func (b *Base) bar() int { return 2 }
func (b *Base) baz() int { return 3 }

type Derived struct {
	Base
}

func (d *Derived) foo() int { return 10 }

func main() {
	d := Derived{}
	var b BaseInterface = &d
	n := 1000000
	sum := 0
	for i := 0; i < n; i++ {
		sum += b.foo() + b.bar() + b.baz()
	}
	fmt.Println(sum)
}
