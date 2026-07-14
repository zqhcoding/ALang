package main

import "fmt"

func main() {
	n := 1000000
	sum := 0
	t1 := "int"
	t2 := "str"
	t3 := "float"
	for i := 0; i < n; i++ {
		if t1 == t2 {
			sum += 1
		} else {
			sum += 2
		}
		_ = t3
	}
	fmt.Println(sum)
}
