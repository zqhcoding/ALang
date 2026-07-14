package main

import "fmt"

func hanoiMoves(n int) int {
	if n == 1 {
		return 1
	}
	return hanoiMoves(n-1) + 1 + hanoiMoves(n-1)
}

func collatzSteps(n int) int {
	if n == 1 {
		return 0
	}
	if n%2 == 0 {
		return 1 + collatzSteps(n/2)
	}
	return 1 + collatzSteps(3*n+1)
}

func sumCollatz(limit int) int {
	total := 0
	for i := 1; i <= limit; i++ {
		total += collatzSteps(i)
	}
	return total
}

func gcd(a, b int) int {
	if b == 0 {
		return a
	}
	return gcd(b, a%b)
}

func sumGcd(limit int) int {
	total := 0
	for i := 1; i <= limit; i++ {
		total += gcd(i*181+7, i*257+11)
	}
	return total
}

func treeSum(depth int, val int) int {
	if depth == 0 {
		return val
	}
	return treeSum(depth-1, val*2+1) + treeSum(depth-1, val*3+2)
}

func main() {
	fmt.Printf("%d%d%d%d\n", hanoiMoves(21), sumCollatz(200), sumGcd(1000), treeSum(12, 1))
}
