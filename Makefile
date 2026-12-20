PYTHON ?= python3
SDK ?=
JOBS ?= 2
.PHONY: all check
all:
	$(PYTHON) tools/standalone.py --sdk "$(SDK)" --jobs $(JOBS)
check:
	$(PYTHON) tools/standalone.py --sdk "$(SDK)" --jobs $(JOBS) --check
