package main

import "fmt"

func sumDigits(n int) int {
	if n == 0 {
		return 0
	}
	return (n % 10) + sumDigits(n/10)
}

func main() {
	n := 1000000
	sum := 0
	for i := 1; i < n; i++ {
		sum += sumDigits(i)
	}
	fmt.Println(sum)
}
