package net

import (
	"internal/byteorder"
	"os"
	"syscall"
)

// Each host record contains a byte count, then a network-order address and
// its mask. The provider reports the total required size even on short reads.
func interfaceAddresses(index int, dst []byte) int

func interfaceLinks(index int, dst []byte) int

// Keep the toolchain's newLink conversion, including its tunnel and loopback
// rules for hardware addresses. The C99 adapter supplies the raw fields.
func interfaceTable(index int) ([]Interface, error) {
	if index < 0 || uint64(index) > 0x7fffffff {
		return nil, nil
	}
	const size = 40
	data := make([]byte, 8*size)
	for {
		n := interfaceLinks(index, data)
		if n < 0 {
			return nil, os.NewSyscallError("interfaceTable", syscall.Errno(-n))
		}
		if n <= len(data) {
			data = data[:n]
			break
		}
		data = make([]byte, n)
	}
	var links []Interface
	for len(data) > 0 {
		msg := syscall.IfInfomsg{Index: int32(byteorder.LEUint32(data)), Flags: byteorder.LEUint32(data[4:]), Type: byteorder.LEUint16(data[12:])}
		nameEnd, addrEnd := 17+int(data[15]), 32+int(data[14])
		attrs := []syscall.NetlinkRouteAttr{
			{Attr: syscall.RtAttr{Type: syscall.IFLA_IFNAME}, Value: data[16:nameEnd:nameEnd]},
			{Attr: syscall.RtAttr{Type: syscall.IFLA_MTU}, Value: data[8:12:12]},
			{Attr: syscall.RtAttr{Type: syscall.IFLA_ADDRESS}, Value: data[32:addrEnd:addrEnd]},
		}
		links = append(links, *newLink(&msg, attrs))
		data = data[size:]
	}
	return links, nil
}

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
