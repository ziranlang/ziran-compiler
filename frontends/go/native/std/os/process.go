package os

import (
	"errors"
	"syscall"
	"time"
)

func findProcess(pid int) (*Process, error) { return newPIDProcess(pid), nil }

func (p *Process) signal(sig Signal) error {
	s, ok := sig.(syscall.Signal)
	if !ok {
		return errors.New("os: unsupported signal type")
	}
	return p.pidSignal(s)
}

func startProcess(name string, argv []string, attr *ProcAttr) (*Process, error) {
	a := &syscall.ProcAttr{Dir: attr.Dir, Env: attr.Env, Sys: attr.Sys}
	if a.Env == nil {
		a.Env = Environ()
	}
	for _, f := range attr.Files {
		a.Files = append(a.Files, f.Fd())
	}
	pid, _, err := syscall.StartProcess(name, argv, a)
	if err != nil {
		return nil, &PathError{Op: "fork/exec", Path: name, Err: err}
	}
	return newPIDProcess(pid), nil
}

// Let the other goroutines run while the child is using a pipe.
func (p *Process) wait() (*ProcessState, error) {
	var status syscall.WaitStatus
	var usage syscall.Rusage
	for {
		switch p.pidStatus() {
		case statusReleased:
			return nil, syscall.EINVAL
		case statusDone:
			return nil, NewSyscallError("wait", syscall.ECHILD)
		}
		pid, err := syscall.Wait4(p.Pid, &status, syscall.WNOHANG, &usage)
		if err == syscall.EINTR {
			continue
		}
		if err != nil {
			return nil, NewSyscallError("wait", err)
		}
		if pid > 0 {
			p.doRelease(statusDone)
			return &ProcessState{pid: pid, status: status, rusage: &usage}, nil
		}
		time.Sleep(time.Millisecond)
	}
}

// Chdir changes the working directory used for relative paths.
func Chdir(dir string) error {
	if err := syscall.Chdir(dir); err != nil {
		return &PathError{Op: "chdir", Path: dir, Err: err}
	}
	return nil
}

func Getwd() (string, error) {
	if path := Getenv("PWD"); len(path) > 0 && path[0] == '/' {
		dot, err := statNolog(".")
		if err != nil {
			return "", err
		}
		if dir, err := statNolog(path); err == nil && SameFile(dot, dir) {
			return path, nil
		}
	}
	path, err := syscall.Getwd()
	return path, NewSyscallError("getwd", err)
}
