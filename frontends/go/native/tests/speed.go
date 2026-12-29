package main

import "fmt"

func fib(n int) int {
	if n < 2 {
		return n
	}
	return fib(n-1) + fib(n-2)
}

func primes(limit int) int {
	sieve := make([]int, limit)
	count := 0
	for i := 2; i < limit; i++ {
		if sieve[i] == 0 {
			count++
			for j := i * 2; j < limit; j += i {
				sieve[j] = 1
			}
		}
	}
	return count
}

func daysBefore(year int) int {
	return year*365 + (year+3)/4 - (year+99)/100 + (year+399)/400
}

func days(rounds int) int {
	total := 0
	for i := 0; i < rounds; i++ {
		total = (total + daysBefore(i%9999)) % 1000003
	}
	return total
}

func main() {
	fmt.Println(fib(32))
	fmt.Println(primes(1000000))
	fmt.Println(days(5000000))
}
