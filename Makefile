PYTHON ?= python3
SDK ?=
JOBS ?= 2
.PHONY: all check check-all
all:
	$(PYTHON) tools/standalone.py --sdk "$(SDK)" --jobs $(JOBS)
check:
	$(PYTHON) -B tests/test_scope.py $(if $(BASE),--base "$(BASE)") --sdk "$(SDK)" --jobs $(JOBS)
check-all:
	$(PYTHON) tools/standalone.py --sdk "$(SDK)" --jobs $(JOBS) --check
