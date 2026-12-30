package main

import "net"

func main() {
	links, err := net.Interfaces()
	if err != nil {
		panic(err)
	}
	var fingerprint uint64
	for _, link := range links {
		byIndex, err := net.InterfaceByIndex(link.Index)
		if err != nil || byIndex.Name != link.Name {
			panic("index lookup")
		}
		byName, err := net.InterfaceByName(link.Name)
		if err != nil || byName.Index != link.Index {
			panic("name lookup")
		}
		value := uint64(link.Index)*65537 + uint64(link.Flags)*257 + uint64(link.MTU)
		for i := 0; i < len(link.Name); i++ {
			value = value*257 + uint64(link.Name[i])
		}
		for _, b := range link.HardwareAddr {
			value = value*257 + uint64(b)
		}
		fingerprint += value
	}
	println(len(links), fingerprint)
	_, err = net.InterfaceByIndex(1<<32 + 1)
	println(err != nil)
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
