package main

import (
	"os"
	"syscall"
)

func main() {
	println(os.Getpid() > 0, os.Getpid() == syscall.Getpid(), os.Getppid() == syscall.Getppid())
	p, err := os.FindProcess(os.Getpid())
	if err != nil {
		panic(err)
	}
	println(p.Pid == os.Getpid(), p.Signal(syscall.Signal(0)) == nil)
	println(p.Release() == nil, p.Signal(syscall.Signal(0)) != nil)
	var uninitialized os.Process
	println(uninitialized.Signal(syscall.Signal(0)) != nil)
	tv := syscall.Timeval{Sec: 2, Usec: 935}
	println(tv.Nano())
	var state *os.ProcessState
	println(state.ExitCode(), state.String())
	for _, w := range []syscall.WaitStatus{0, 7 << 8, 0x8b, 0xffff, 0x3057f} {
		println(w.Exited(), w.ExitStatus(), w.Signaled(), int(w.Signal()), w.CoreDump(), w.Stopped(), int(w.StopSignal()), w.TrapCause(), w.Continued())
	}
	host, err := os.Hostname()
	println(host != "", err == nil, os.Interrupt == syscall.SIGINT, os.Kill == syscall.SIGKILL)
	data := []byte("abc")
	vec := []syscall.Iovec{{Base: &data[0]}}
	vec[0].SetLen(len(data))
	println(*vec[0].Base, vec[0].Len)
	var conn syscall.RawConn
	println(conn == nil, syscall.AF_INET != syscall.AF_INET6, syscall.MSG_PEEK != 0)
	attr := syscall.ProcAttr{Sys: &syscall.SysProcAttr{
		Credential:  &syscall.Credential{Uid: 17},
		UidMappings: []syscall.SysProcIDMap{{Size: 8}},
	}}
	println(attr.Sys.Credential.Uid, attr.Sys.UidMappings[0].Size, os.Getpagesize() == syscall.Getpagesize())
	os.Clearenv()
	println(len(os.Environ()), os.Setenv("TEST", "first=value") == nil)
	before := os.Environ()
	saved := os.Getenv("TEST")
	println(syscall.Setenv("TEST", "second") == nil, os.Getenv("TEST"))
	println(os.Unsetenv("TEST") == nil, os.Getenv("TEST") == "", saved, before[0])
	println(os.Setenv("BAD=KEY", "x") != nil, os.Setenv("TEST", "x\x00y") != nil)
	println(os.Setenv("EMPTY", "") == nil)
	_, ok := os.LookupEnv("EMPTY")
	println(ok, len(os.Environ()))
	os.Clearenv()
	println(len(syscall.Environ()))
}
