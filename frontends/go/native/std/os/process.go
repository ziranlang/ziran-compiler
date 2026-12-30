package os

import (
	"errors"
	"syscall"
)

func findProcess(pid int) (*Process, error) { return newPIDProcess(pid), nil }

func (p *Process) signal(sig Signal) error {
	s, ok := sig.(syscall.Signal)
	if !ok {
		return errors.New("os: unsupported signal type")
	}
	return p.pidSignal(s)
}
