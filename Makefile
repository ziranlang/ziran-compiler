PYTHON ?= python3
SDK ?=
JOBS ?= 2
.PHONY: all check
all:
	$(PYTHON) standalone.py --sdk "$(SDK)" --jobs $(JOBS)
check:
	$(PYTHON) standalone.py --sdk "$(SDK)" --jobs $(JOBS) --check
