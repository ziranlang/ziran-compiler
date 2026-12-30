package main

import (
	"io"
	"os"
	"os/exec"
	"os/signal"
	"syscall"
	"time"
)

func pipes() {
	null, err := os.OpenFile(os.DevNull, os.O_RDWR, 0)
	if err != nil {
		panic(err)
	}
	n, err := null.WriteString("discard")
	println(n, err == nil)
	var buf [8]byte
	n, err = null.Read(buf[:])
	println(n, err == io.EOF, null.Close() == nil)
	r, w, err := os.Pipe()
	if err != nil {
		panic(err)
	}
	n, err = w.WriteString("pipe")
	println(n, err == nil, w.Close() == nil)
	n, err = r.Read(buf[:])
	println(string(buf[:n]), err == nil)
	n, err = r.Read(buf[:])
	println(n, err == io.EOF, r.Close() == nil)
	println(syscall.Pipe2(make([]int, 1), 0) == syscall.EINVAL)
}

func child() {
	cmd := exec.Command("/bin/sh", "-c", `printf output; printf error >&2; exit 3`)
	output, cmdErr := cmd.CombinedOutput()
	println(string(output), cmdErr != nil, cmd.ProcessState.ExitCode())
	r, w, err := os.Pipe()
	if err != nil {
		panic(err)
	}
	attr := &os.ProcAttr{Dir: "/", Env: []string{"VALUE=exact"}, Files: []*os.File{nil, w, os.Stderr}}
	p, err := os.StartProcess("/bin/sh", []string{"child", "-c", `printf '%s' "$VALUE:$PWD:$1"; exit 37`, "name", "arg"}, attr)
	if err != nil {
		panic(err)
	}
	w.Close()
	state, err := p.Wait()
	if err != nil {
		panic(err)
	}
	data, err := io.ReadAll(r)
	println(string(data), err == nil, r.Close() == nil, state.Pid() == p.Pid, state.ExitCode(), state.Success(), state.Exited())
	println(state.SysUsage().(*syscall.Rusage).Minflt > 0, state.UserTime() >= 0, state.SystemTime() >= 0)
	_, err = p.Wait()
	println(err != nil, p.Signal(syscall.Signal(0)) == os.ErrProcessDone)
	_, err = os.StartProcess("/missing-ziran-test-process", []string{"none"}, &os.ProcAttr{})
	println(os.IsNotExist(err))
	_, err = os.StartProcess("/bin/true", []string{"bad\x00arg"}, &os.ProcAttr{})
	println(err != nil)
}

func signals() {
	sig := syscall.SIGWINCH
	first, second := make(chan os.Signal, 1), make(chan os.Signal, 1)
	signal.Notify(first, sig)
	signal.Notify(second, sig)
	for i := 0; i < 2; i++ {
		if err := syscall.Kill(os.Getpid(), sig); err != nil {
			panic(err)
		}
		select {
		case got := <-second:
			println(got == sig)
		case <-time.After(2 * time.Second):
			panic("missing signal")
		}
		if i == 0 {
			println((<-first) == sig)
			signal.Stop(first)
		}
	}
	signal.Stop(second)
	println(len(first))
	signal.Ignore(sig)
	println(signal.Ignored(sig))
	signal.Reset(sig)
}

func main() {
	signals()
	child()
	pipes()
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
	wd, err := os.Getwd()
	println(err == nil, len(wd) > 0 && wd[0] == '/')
	_, err = syscall.Getcwd(make([]byte, 1))
	println(err == syscall.ERANGE)
	var uts syscall.Utsname
	if err := syscall.Uname(&uts); err != nil {
		panic(err)
	}
	println(uts.Sysname[0] == 'L', uts.Release[0] >= '0', uts.Machine[0] != 0, syscall.Uname(nil) == syscall.EFAULT)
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
