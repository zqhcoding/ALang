package main

import "fmt"

type Counter struct {
	count int
}

func (c *Counter) Inc() int {
	c.count++
	return c.count
}

func (c *Counter) Dec() int {
	c.count--
	return c.count
}

func (c *Counter) Get() int {
	return c.count
}

func (c *Counter) Reset() int {
	c.count = 0
	return c.count
}

func main() {
	c := Counter{0}
	n := 1000000
	sum := 0
	for i := 0; i < n; i++ {
		sum += c.Inc()
		sum += c.Dec()
		sum += c.Get()
	}
	fmt.Println(sum)
}
