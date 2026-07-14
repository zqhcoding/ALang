package main

import "fmt"

func level3(n int) int {
	if n < 0 {
		panic(1)
	}
	return n
}

func level2(n int) int {
	return level3(n) * 2
}

func level1(n int) int {
	return level2(n) + 1
}

func main() {
	n := 100000
	sum := 0
	for i := 0; i < n; i++ {
		func() {
			defer func() { recover() }()
			sum += level1(i)
		}()
		func() {
			defer func() {
				recover()
				sum += 1
			}()
			level1(-1)
		}()
	}
	fmt.Println(sum)
}
