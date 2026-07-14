package main

import (
	"bytes"
	"fmt"
)

func main() {
	n := 10000
	var buf bytes.Buffer
	for i := 0; i < n; i++ {
		buf.WriteByte('a')
	}
	fmt.Println(buf.Len())
}
