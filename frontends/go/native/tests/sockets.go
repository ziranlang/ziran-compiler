package main

import "syscall"

func must(err error) {
	if err != nil {
		panic(err)
	}
}

func main() {
	listener()
	println(syscall.SOMAXCONN, syscall.IPPROTO_TCP, syscall.TCP_NODELAY, syscall.IP_TTL, syscall.IPV6_V6ONLY)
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

func listener() {
	println(syscall.Bind(-1, &syscall.SockaddrInet4{Port: -1}) == syscall.EINVAL)
	println(syscall.Connect(-1, &syscall.SockaddrInet6{Port: 65536}) == syscall.EINVAL)
	server, err := syscall.Socket(syscall.AF_UNIX, syscall.SOCK_STREAM|syscall.SOCK_NONBLOCK, 0)
	must(err)
	defer syscall.Close(server)
	must(syscall.Bind(server, &syscall.SockaddrUnix{}))
	addr, err := syscall.Getsockname(server)
	must(err)
	name := addr.(*syscall.SockaddrUnix).Name
	println(len(name) > 1, name[0] == '@')
	must(syscall.Listen(server, 1))
	_, _, err = syscall.Accept(server)
	println(err == syscall.EAGAIN)
	client, err := syscall.Socket(syscall.AF_UNIX, syscall.SOCK_STREAM, 0)
	must(err)
	defer syscall.Close(client)
	must(syscall.Connect(client, addr))
	peer, err := syscall.Getpeername(client)
	must(err)
	println(peer.(*syscall.SockaddrUnix).Name == name)
	fd, _, err := syscall.Accept4(server, syscall.SOCK_CLOEXEC)
	must(err)
	defer syscall.Close(fd)
	_, err = syscall.Write(client, []byte("connected"))
	must(err)
	var b [16]byte
	n, err := syscall.Read(fd, b[:])
	must(err)
	println(string(b[:n]))
}
