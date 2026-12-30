# This package exports the C99 host frontend: preprocessing, parsing, typing and lowering.
C99_FRONTEND_ROOT ?= src/compiler/frontends/c99
C99_FRONTEND_SDK ?= .
C99_FRONTEND_BUILD ?= $(BUILD_DIR)
C99_FRONTEND_CACHE ?= $(PROJECT_CACHE)
C99_FRONTEND_CC ?= $(CC)
C99_FRONTEND_FLAGS ?= -std=gnu11 -O2 -Wall -Wextra -DZIRAN_NATIVE
C99_FRONTEND_UNITS := lexer preproc parser types lower machine
C99_FRONTEND_SOURCES := $(C99_FRONTEND_UNITS:%=$(C99_FRONTEND_ROOT)/%.c)
C99_FRONTEND_ARCHIVE := $(C99_FRONTEND_BUILD)/libziran-c99.a
C99_FRONTEND_DEPENDENCIES := $(C99_FRONTEND_CACHE)/c99-headers.d
C99_FRONTEND_HEADERS := $(wildcard $(C99_FRONTEND_ROOT)/*.h $(C99_FRONTEND_ROOT)/*.inc)

$(C99_FRONTEND_ARCHIVE): $(C99_FRONTEND_SOURCES) $(C99_FRONTEND_HEADERS) $(C99_FRONTEND_ROOT)/frontend.mk $(COMPILER_HEADERS) $(ZX_HEADERS)
	@mkdir -p "$(C99_FRONTEND_BUILD)" "$(C99_FRONTEND_CACHE)"
	@set -e; objects=$$(mktemp -d "$(C99_FRONTEND_CACHE)/c99.XXXXXXXX"); \
	archive=$$(mktemp "$(@D)/.libziran-c99.XXXXXXXX"); \
	trap 'rm -rf "$$objects"; rm -f "$$archive"' EXIT; \
	for unit in $(C99_FRONTEND_UNITS); do \
	  $(C99_FRONTEND_CC) $(C99_FRONTEND_FLAGS) -I$(C99_FRONTEND_SDK)/src \
	    -MMD -MP -MF "$$objects/$$unit.d" -MT "$@" \
	    -c "$(C99_FRONTEND_ROOT)/$$unit.c" -o "$$objects/$$unit.o"; \
	done; \
	$(AR) rcs "$$objects/libziran-c99.a" $(C99_FRONTEND_UNITS:%="$$objects/%.o"); \
	cat $(C99_FRONTEND_UNITS:%="$$objects/%.d") > "$$objects/c99.d"; \
	cat "$$objects/libziran-c99.a" > "$$archive"; \
	mv -f "$$archive" "$@"; \
	mv "$$objects/c99.d" "$(C99_FRONTEND_DEPENDENCIES)"

-include $(C99_FRONTEND_DEPENDENCIES)
