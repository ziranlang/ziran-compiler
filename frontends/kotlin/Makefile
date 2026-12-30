PYTHON ?= python3
SDK ?=
JOBS ?= 1
.PHONY: all check
all:
	$(PYTHON) package.py --sdk "$(SDK)" --jobs $(JOBS)
check:
	$(PYTHON) package.py --sdk "$(SDK)" --jobs $(JOBS) --check
