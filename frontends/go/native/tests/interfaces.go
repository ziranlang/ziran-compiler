package main

import "net"

func main() {
	addrs, err := net.InterfaceAddrs()
	if err != nil {
		panic(err)
	}
	// Compare the complete set independent of enumeration order without logging addresses.
	var sum uint64
	for _, addr := range addrs {
		network := addr.(*net.IPNet)
		if len(network.IP) != 16 || (len(network.Mask) != 4 && len(network.Mask) != 16) {
			panic("bad network")
		}
		var value uint64
		for _, b := range network.IP {
			value = value*257 + uint64(b)
		}
		for _, b := range network.Mask {
			value = value*257 + uint64(b)
		}
		sum += value
	}
	println(len(addrs), sum)
	none, err := (&net.Interface{Index: 0}).Addrs()
	println(len(none), err == nil)
}
