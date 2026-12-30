package main

import "syscall"

func must(err error) {
	if err != nil {
		panic(err)
	}
}

func main() {
	listener()
	datagrams()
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

func datagrams() {
	var fd [2]int
	var addr [2]syscall.Sockaddr
	for i := range fd {
		var err error
		fd[i], err = syscall.Socket(syscall.AF_UNIX, syscall.SOCK_DGRAM|syscall.SOCK_NONBLOCK, 0)
		must(err)
		defer syscall.Close(fd[i])
		must(syscall.Bind(fd[i], &syscall.SockaddrUnix{}))
		addr[i], err = syscall.Getsockname(fd[i])
		must(err)
	}
	var b [4]byte
	must(syscall.Sendto(fd[0], []byte("hello"), 0, addr[1]))
	n, from, err := syscall.Recvfrom(fd[1], b[:], syscall.MSG_PEEK|syscall.MSG_TRUNC)
	must(err)
	println(n, string(b[:]), from.(*syscall.SockaddrUnix).Name == addr[0].(*syscall.SockaddrUnix).Name)
	n, _, err = syscall.Recvfrom(fd[1], b[:], 0)
	must(err)
	println(n, string(b[:n]))
	_, _, err = syscall.Recvfrom(fd[1], b[:], 0)
	println(err == syscall.EAGAIN)
	must(syscall.Sendto(fd[0], nil, 0, addr[1]))
	n, _, err = syscall.Recvfrom(fd[1], b[:], 0)
	println(n, err == nil)
}
