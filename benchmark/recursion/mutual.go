package main

import "fmt"

func mutual2f(k, n int) int {
	if n <= 0 {
		return 0
	}
	return mutual2f((k+1)%2, n-1) + 1
}

func mutual3f(k, n int) int {
	if n <= 0 {
		return 0
	}
	return mutual3f((k+1)%3, n-1) + 1
}

func mutual4f(k, n int) int {
	if n <= 0 {
		return 0
	}
	return mutual4f((k+1)%4, n-1) + 1
}

func mutual5f(k, n int) int {
	if n <= 0 {
		return 0
	}
	return mutual5f((k+1)%5, n-1) + 1
}

func mutual10f(k, n int) int {
	if n <= 0 {
		return 0
	}
	return mutual10f((k+1)%10, n-1) + 1
}

func main() {
	r2 := 0
	for i := 0; i < 5000; i++ {
		r2 += mutual2f(0, 20)
	}
	r3 := 0
	for i := 0; i < 3333; i++ {
		r3 += mutual3f(0, 20)
	}
	r4 := 0
	for i := 0; i < 2500; i++ {
		r4 += mutual4f(0, 20)
	}
	r5 := 0
	for i := 0; i < 2000; i++ {
		r5 += mutual5f(0, 20)
	}
	r10 := 0
	for i := 0; i < 1000; i++ {
		r10 += mutual10f(0, 20)
	}
	fmt.Printf("%d%d%d%d%d\n", r2, r3, r4, r5, r10)
}
