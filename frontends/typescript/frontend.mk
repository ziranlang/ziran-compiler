# This package exports the TypeScript and JavaScript host frontend, including the shared lexer and expression parser.
TYPESCRIPT_FRONTEND_ROOT ?= src/compiler/frontends/typescript
TYPESCRIPT_FRONTEND_SDK ?= .
TYPESCRIPT_FRONTEND_BUILD ?= $(BUILD_DIR)
TYPESCRIPT_FRONTEND_CACHE ?= $(PROJECT_CACHE)
TYPESCRIPT_FRONTEND_CC ?= $(CC)
TYPESCRIPT_FRONTEND_FLAGS ?= -std=gnu11 -O2 -Wall -Wextra -DZIRAN_NATIVE
TYPESCRIPT_FRONTEND_UNITS := lexer parser type_syntax jsx library
TYPESCRIPT_FRONTEND_SOURCES := $(TYPESCRIPT_FRONTEND_UNITS:%=$(TYPESCRIPT_FRONTEND_ROOT)/%.c)
TYPESCRIPT_FRONTEND_ARCHIVE := $(TYPESCRIPT_FRONTEND_BUILD)/libziran-typescript.a
TYPESCRIPT_FRONTEND_DEPENDENCIES := $(TYPESCRIPT_FRONTEND_CACHE)/typescript-headers.d
TYPESCRIPT_FRONTEND_HEADERS := $(wildcard $(TYPESCRIPT_FRONTEND_ROOT)/*.h $(TYPESCRIPT_FRONTEND_ROOT)/*.inc)

$(TYPESCRIPT_FRONTEND_ARCHIVE): $(TYPESCRIPT_FRONTEND_SOURCES) $(TYPESCRIPT_FRONTEND_HEADERS) $(TYPESCRIPT_FRONTEND_ROOT)/frontend.mk $(COMPILER_HEADERS) $(ZX_HEADERS)
	@mkdir -p "$(TYPESCRIPT_FRONTEND_BUILD)" "$(TYPESCRIPT_FRONTEND_CACHE)"
	@set -e; objects=$$(mktemp -d "$(TYPESCRIPT_FRONTEND_CACHE)/typescript.XXXXXXXX"); \
	archive=$$(mktemp "$(@D)/.libziran-typescript.XXXXXXXX"); \
	trap 'rm -rf "$$objects"; rm -f "$$archive"' EXIT; \
	for unit in $(TYPESCRIPT_FRONTEND_UNITS); do \
	  $(TYPESCRIPT_FRONTEND_CC) $(TYPESCRIPT_FRONTEND_FLAGS) -I$(TYPESCRIPT_FRONTEND_SDK)/src \
	    -MMD -MP -MF "$$objects/$$unit.d" -MT "$@" \
	    -c "$(TYPESCRIPT_FRONTEND_ROOT)/$$unit.c" -o "$$objects/$$unit.o"; \
	done; \
	$(AR) rcs "$$objects/libziran-typescript.a" $(TYPESCRIPT_FRONTEND_UNITS:%="$$objects/%.o"); \
	cat $(TYPESCRIPT_FRONTEND_UNITS:%="$$objects/%.d") > "$$objects/typescript.d"; \
	cat "$$objects/libziran-typescript.a" > "$$archive"; \
	mv -f "$$archive" "$@"; \
	mv "$$objects/typescript.d" "$(TYPESCRIPT_FRONTEND_DEPENDENCIES)"

-include $(TYPESCRIPT_FRONTEND_DEPENDENCIES)
