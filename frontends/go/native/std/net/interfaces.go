package net

import (
	"os"
	"syscall"
)

// Each host record contains a byte count, then a network-order address and
// its mask. The provider reports the total required size even on short reads.
func interfaceAddresses(index int, dst []byte) int

func interfaceAddrTable(ifi *Interface) ([]Addr, error) {
	index := 0
	if ifi != nil {
		index = ifi.Index
		if index <= 0 || uint64(index) > 0xffffffff {
			return nil, nil
		}
	}
	data := make([]byte, 512)
	for {
		n := interfaceAddresses(index, data)
		if n < 0 {
			return nil, os.NewSyscallError("getifaddrs", syscall.Errno(-n))
		}
		if n <= len(data) {
			data = data[:n]
			break
		}
		data = make([]byte, n)
	}
	var addrs []Addr
	for len(data) > 0 {
		size := int(data[0])
		data = data[1:]
		ip := IP(data[:size:size])
		mask := IPMask(data[size : 2*size : 2*size])
		data = data[2*size:]
		if size == IPv4len {
			ip = IPv4(ip[0], ip[1], ip[2], ip[3])
		}
		addrs = append(addrs, &IPNet{IP: ip, Mask: mask})
	}
	return addrs, nil
}
