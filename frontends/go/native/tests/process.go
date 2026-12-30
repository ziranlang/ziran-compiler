package main

import (
	"os"
	"syscall"
)

func main() {
	host, err := os.Hostname()
	println(host != "", err == nil, os.Interrupt == syscall.SIGINT, os.Kill == syscall.SIGKILL)
	var conn syscall.RawConn
	println(conn == nil, syscall.AF_INET != syscall.AF_INET6, syscall.MSG_PEEK != 0)
	p := syscall.ProcAttr{Sys: &syscall.SysProcAttr{
		Credential:  &syscall.Credential{Uid: 17},
		UidMappings: []syscall.SysProcIDMap{{Size: 8}},
	}}
	println(p.Sys.Credential.Uid, p.Sys.UidMappings[0].Size, os.Getpagesize() == syscall.Getpagesize())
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
