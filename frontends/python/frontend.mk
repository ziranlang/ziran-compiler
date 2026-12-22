# This package exports the Python host frontend; the grammar runs in python3 at compile time.
PYTHON_FRONTEND_ROOT ?= src/compiler/frontends/python
PYTHON_FRONTEND_SDK ?= .
PYTHON_FRONTEND_BUILD ?= $(BUILD_DIR)
PYTHON_FRONTEND_CACHE ?= $(PROJECT_CACHE)
PYTHON_FRONTEND_CC ?= $(CC)
PYTHON_FRONTEND_FLAGS ?= -std=gnu11 -O2 -Wall -Wextra -DZIRAN_NATIVE
PYTHON_FRONTEND_UNITS := parser
PYTHON_FRONTEND_SOURCES := $(PYTHON_FRONTEND_UNITS:%=$(PYTHON_FRONTEND_ROOT)/%.c)
PYTHON_FRONTEND_ARCHIVE := $(PYTHON_FRONTEND_BUILD)/libziran-python.a
PYTHON_FRONTEND_DEPENDENCIES := $(PYTHON_FRONTEND_CACHE)/python-headers.d
PYTHON_FRONTEND_HEADERS := $(wildcard $(PYTHON_FRONTEND_ROOT)/*.h $(PYTHON_FRONTEND_ROOT)/*.inc)

$(PYTHON_FRONTEND_ARCHIVE): $(PYTHON_FRONTEND_SOURCES) $(PYTHON_FRONTEND_HEADERS) $(PYTHON_FRONTEND_ROOT)/frontend.mk $(COMPILER_HEADERS) $(ZX_HEADERS)
	@mkdir -p "$(PYTHON_FRONTEND_BUILD)" "$(PYTHON_FRONTEND_CACHE)"
	@set -e; objects=$$(mktemp -d "$(PYTHON_FRONTEND_CACHE)/python.XXXXXXXX"); \
	archive=$$(mktemp "$(@D)/.libziran-python.XXXXXXXX"); \
	trap 'rm -rf "$$objects"; rm -f "$$archive"' EXIT; \
	for unit in $(PYTHON_FRONTEND_UNITS); do \
	  $(PYTHON_FRONTEND_CC) $(PYTHON_FRONTEND_FLAGS) -I$(PYTHON_FRONTEND_SDK)/src \
	    -MMD -MP -MF "$$objects/$$unit.d" -MT "$@" \
	    -c "$(PYTHON_FRONTEND_ROOT)/$$unit.c" -o "$$objects/$$unit.o"; \
	done; \
	$(AR) rcs "$$objects/libziran-python.a" $(PYTHON_FRONTEND_UNITS:%="$$objects/%.o"); \
	cat $(PYTHON_FRONTEND_UNITS:%="$$objects/%.d") > "$$objects/python.d"; \
	cat "$$objects/libziran-python.a" > "$$archive"; \
	mv -f "$$archive" "$@"; \
	mv "$$objects/python.d" "$(PYTHON_FRONTEND_DEPENDENCIES)"

-include $(PYTHON_FRONTEND_DEPENDENCIES)
