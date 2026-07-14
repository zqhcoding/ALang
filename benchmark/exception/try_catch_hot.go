package main

import "fmt"

func riskyCompute(n int) int {
	if n%100 == 0 {
		panic(1)
	}
	return n * 2
}

func main() {
	n := 1000000
	sum := 0
	for i := 1; i < n; i++ {
		func() {
			defer func() {
				if recover() != nil {
					sum += 1
				}
			}()
			sum += riskyCompute(i)
		}()
	}
	fmt.Println(sum)
}
