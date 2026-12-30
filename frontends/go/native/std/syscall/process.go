package syscall

func Getpagesize() int
func setenv(key, value string) int
func unsetenv(key string) int
func Clearenv()
func entry(i int) *string

func containsByte(s string, c byte) bool {
	for i := 0; i < len(s); i++ {
		if s[i] == c {
			return true
		}
	}
	return false
}

func Setenv(key, value string) error {
	if key == "" || containsByte(key, '=') || containsByte(key, 0) || containsByte(value, 0) {
		return EINVAL
	}
	_, err := check(setenv(key, value))
	return err
}

func Unsetenv(key string) error {
	if key == "" || containsByte(key, '=') || containsByte(key, 0) {
		return nil
	}
	_, err := check(unsetenv(key))
	return err
}

func Environ() []string {
	var result []string
	for i := 0; ; i++ {
		item := entry(i)
		if item == nil {
			return result
		}
		result = append(result, *item)
	}
}
