package main

import "syscall"

func must(err error) {
	if err != nil {
		panic(err)
	}
}

func main() {
	println(syscall.IPPROTO_TCP, syscall.TCP_NODELAY, syscall.IP_TTL, syscall.IPV6_V6ONLY)
	fd, err := syscall.Socket(syscall.AF_UNIX, syscall.SOCK_STREAM|syscall.SOCK_CLOEXEC, 0)
	must(err)
	println(syscall.Listen(fd, 1) == syscall.EINVAL)
	must(syscall.Close(fd))
	for _, kind := range []int{syscall.SOCK_STREAM, syscall.SOCK_DGRAM, syscall.SOCK_SEQPACKET} {
		pair, err := syscall.Socketpair(syscall.AF_UNIX, kind|syscall.SOCK_NONBLOCK, 0)
		must(err)
		a, b := pair[0], pair[1]
		typ, err := syscall.GetsockoptInt(a, syscall.SOL_SOCKET, syscall.SO_TYPE)
		must(err)
		must(syscall.SetsockoptInt(a, syscall.SOL_SOCKET, syscall.SO_KEEPALIVE, 1))
		value, err := syscall.GetsockoptInt(a, syscall.SOL_SOCKET, syscall.SO_KEEPALIVE)
		must(err)
		var buf [12]byte
		_, err = syscall.Read(b, buf[:])
		println(typ == kind, value, err == syscall.EAGAIN)
		n, err := syscall.Write(a, []byte("hello"))
		must(err)
		m, err := syscall.Read(b, buf[:])
		must(err)
		println(n, m, string(buf[:m]))
		if kind == syscall.SOCK_STREAM {
			must(syscall.Shutdown(a, syscall.SHUT_WR))
			n, err = syscall.Read(b, buf[:])
			println(n, err == nil)
			_, err = syscall.Write(b, []byte("ack"))
			must(err)
			m, err = syscall.Read(a, buf[:])
			must(err)
			println(string(buf[:m]))
		}
		must(syscall.Close(a))
		must(syscall.Close(b))
		_, err = syscall.GetsockoptInt(b, syscall.SOL_SOCKET, syscall.SO_TYPE)
		println(err == syscall.EBADF)
	}
}
