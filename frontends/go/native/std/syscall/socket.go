package syscall

import "unsafe"

// Socket options and flags use the C99 descriptor ABI, which differs from
// the architecture used to select portable Go sources.
const (
	SOCK_STREAM    = 1
	SOCK_DGRAM     = 2
	SOCK_RAW       = 3
	SOCK_SEQPACKET = 5
	SOCK_NONBLOCK  = O_NONBLOCK
	SOCK_CLOEXEC   = O_CLOEXEC
	SHUT_RD        = 0
	SHUT_WR        = 1
	SHUT_RDWR      = 2
	SOL_SOCKET     = 1
	SO_REUSEADDR   = 2
	SO_TYPE        = 3
	SO_ERROR       = 4
	SO_BROADCAST   = 6
	SO_KEEPALIVE   = 9
	SO_ACCEPTCONN  = 30
	SO_PROTOCOL    = 38
	SO_DOMAIN      = 39
)

func socket(domain, typ, proto int) int
func socketpair(domain, typ, proto int, first, second *int32) int
func shutdown(fd, how int) int
func listen(fd, backlog int) int
func setOption(fd, level, option int, value int32) int
func getOption(fd, level, option int, value *int32) int

func Socket(domain, typ, proto int) (int, error) { return check(socket(domain, typ, proto)) }
func Socketpair(domain, typ, proto int) ([2]int, error) {
	var x, y int32
	if _, err := check(socketpair(domain, typ, proto, &x, &y)); err != nil {
		return [2]int{}, err
	}
	return [2]int{int(x), int(y)}, nil
}
func Shutdown(fd, how int) error   { _, err := check(shutdown(fd, how)); return err }
func Listen(fd, backlog int) error { _, err := check(listen(fd, backlog)); return err }
func SetsockoptInt(fd, level, opt, value int) error {
	_, err := check(setOption(fd, level, opt, int32(value)))
	return err
}
func GetsockoptInt(fd, level, opt int) (int, error) {
	var value int32
	_, err := check(getOption(fd, level, opt, &value))
	return int(value), err
}

func bindAddress(fd int, addr unsafe.Pointer, n _Socklen) int
func connectAddress(fd int, addr unsafe.Pointer, n _Socklen) int
func acceptAddress(fd int, addr *RawSockaddrAny, n *_Socklen, flags int) int
func peerAddress(fd int, addr *RawSockaddrAny, n *_Socklen) int
func localAddress(fd int, addr *RawSockaddrAny, n *_Socklen) int

func bind(fd int, addr unsafe.Pointer, n _Socklen) error {
	_, err := check(bindAddress(fd, addr, n))
	return err
}
func connect(fd int, addr unsafe.Pointer, n _Socklen) error {
	_, err := check(connectAddress(fd, addr, n))
	return err
}
func accept4(fd int, addr *RawSockaddrAny, n *_Socklen, flags int) (int, error) {
	return check(acceptAddress(fd, addr, n, flags))
}
func getpeername(fd int, addr *RawSockaddrAny, n *_Socklen) error {
	_, err := check(peerAddress(fd, addr, n))
	return err
}
func getsockname(fd int, addr *RawSockaddrAny, n *_Socklen) error {
	_, err := check(localAddress(fd, addr, n))
	return err
}

func receiveFrom(fd int, p []byte, flags int, addr *RawSockaddrAny, n *_Socklen) int
func sendTo(fd int, p []byte, flags int, addr unsafe.Pointer, n _Socklen) int

func recvfrom(fd int, p []byte, flags int, addr *RawSockaddrAny, n *_Socklen) (int, error) {
	return check(receiveFrom(fd, p, flags, addr, n))
}
func sendto(fd int, p []byte, flags int, addr unsafe.Pointer, n _Socklen) error {
	_, err := check(sendTo(fd, p, flags, addr, n))
	return err
}

// Linux mmsghdr adds a result length and alignment padding to msghdr.
type batchMessage struct {
	Header Msghdr
	Len    uint32
	_      [4]byte
}

func transferBatch(send bool, fd int, messages *batchMessage, count uint32, flags int) int

func socketBatch(trap, fd, vec, count, flags, timeout, unused uintptr) (uintptr, uintptr, Errno) {
	if trap == SYS_RECVMMSG && timeout != 0 {
		return ^uintptr(0), 0, ENOTSUP
	}
	n := transferBatch(trap == SYS_SENDMMSG, int(fd), (*batchMessage)(unsafe.Pointer(vec)), uint32(count), int(flags))
	if n < 0 {
		return ^uintptr(0), 0, Errno(-n)
	}
	return uintptr(n), 0, 0
}
