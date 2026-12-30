package syscall

// Use fixed-width fields across the C boundary. The C99 headers and a host C
// library each have their own layout for struct stat.
type Timespec struct{ Sec, Nsec int64 }

func (t Timespec) Unix() (int64, int64) { return t.Sec, t.Nsec }

type Stat_t struct {
	Dev, Ino, Nlink  uint64
	Mode, Uid, Gid   uint32
	Size             int64
	Atim, Mtim, Ctim Timespec
}

func statFields(fd int, name string, flags int, byFD bool, out []int64) int
func statAt(fd int, name string, st *Stat_t, flags int, byFD bool) error {
	if containsByte(name, 0) {
		return EINVAL
	}
	var b [13]int64
	if _, err := check(statFields(fd, name, flags, byFD, b[:])); err != nil {
		return err
	}
	*st = Stat_t{Dev: uint64(b[0]), Ino: uint64(b[1]), Nlink: uint64(b[2]), Mode: uint32(b[3]), Uid: uint32(b[4]), Gid: uint32(b[5]), Size: b[6], Atim: Timespec{b[7], b[8]}, Mtim: Timespec{b[9], b[10]}, Ctim: Timespec{b[11], b[12]}}
	return nil
}

func Fstat(fd int, st *Stat_t) error { return statAt(fd, "", st, 0, true) }

func Fstatat(fd int, name string, st *Stat_t, flags int) error {
	return statAt(fd, name, st, flags, false)
}

func Stat(name string, st *Stat_t) error { return Fstatat(-100, name, st, 0) }

func Lstat(name string, st *Stat_t) error { return Fstatat(-100, name, st, 0x100) }

type Fsid struct{ X__val [2]int32 }
type Statfs_t struct {
	Type, Bsize                         int64
	Blocks, Bfree, Bavail, Files, Ffree uint64
	Fsid                                Fsid
	Namelen, Frsize, Flags              int64
}

func volumeFields(fd int, name string, byFD bool, out []int64) int
func volume(fd int, name string, byFD bool, st *Statfs_t) error {
	if containsByte(name, 0) {
		return EINVAL
	}
	var v [12]int64
	if _, err := check(volumeFields(fd, name, byFD, v[:])); err != nil {
		return err
	}
	*st = Statfs_t{Type: v[0], Bsize: v[1], Blocks: uint64(v[2]), Bfree: uint64(v[3]), Bavail: uint64(v[4]), Files: uint64(v[5]), Ffree: uint64(v[6]),
		Fsid: Fsid{[2]int32{int32(v[7]), int32(v[8])}}, Namelen: v[9], Frsize: v[10], Flags: v[11]}
	return nil
}

func Statfs(name string, st *Statfs_t) error { return volume(-1, name, false, st) }
func Fstatfs(fd int, st *Statfs_t) error     { return volume(fd, "", true, st) }

const (
	LOCK_SH = 1
	LOCK_EX = 2
	LOCK_NB = 4
	LOCK_UN = 8
)

func flock(fd, op int) int
func Flock(fd, op int) error { _, err := check(flock(fd, op)); return err }
