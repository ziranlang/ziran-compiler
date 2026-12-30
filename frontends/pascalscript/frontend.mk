PASCALSCRIPT_FRONTEND_ROOT ?= src/compiler/frontends/pascalscript
PASCALSCRIPT_FRONTEND_SDK ?= .
PASCALSCRIPT_FRONTEND_BUILD ?= $(BUILD_DIR)
PASCALSCRIPT_FRONTEND_CACHE ?= $(PROJECT_CACHE)
PASCALSCRIPT_FRONTEND_CC ?= $(CC)
PASCALSCRIPT_FRONTEND_FLAGS ?= -std=gnu11 -O2 -Wall -Wextra -DZIRAN_NATIVE
PASCALSCRIPT_FRONTEND_UNITS := ps_lexer ps_bindings parser
PASCALSCRIPT_FRONTEND_SOURCES := $(PASCALSCRIPT_FRONTEND_UNITS:%=$(PASCALSCRIPT_FRONTEND_ROOT)/%.c)
PASCALSCRIPT_FRONTEND_ARCHIVE := $(PASCALSCRIPT_FRONTEND_BUILD)/libziran-pascalscript.a
PASCALSCRIPT_FRONTEND_DEPENDENCIES := $(PASCALSCRIPT_FRONTEND_CACHE)/pascalscript-headers.d
PASCALSCRIPT_FRONTEND_HEADERS := $(wildcard $(PASCALSCRIPT_FRONTEND_ROOT)/*.h $(PASCALSCRIPT_FRONTEND_ROOT)/*.inc)

$(PASCALSCRIPT_FRONTEND_ARCHIVE): $(PASCALSCRIPT_FRONTEND_SOURCES) $(PASCALSCRIPT_FRONTEND_HEADERS) $(PASCALSCRIPT_FRONTEND_ROOT)/frontend.mk $(COMPILER_HEADERS) $(ZX_HEADERS)
	@mkdir -p "$(PASCALSCRIPT_FRONTEND_BUILD)" "$(PASCALSCRIPT_FRONTEND_CACHE)"
	@set -e; objects=$$(mktemp -d "$(PASCALSCRIPT_FRONTEND_CACHE)/pascalscript.XXXXXXXX"); \
	archive=$$(mktemp "$(@D)/.libziran-pascalscript.XXXXXXXX"); \
	trap 'rm -rf "$$objects"; rm -f "$$archive"' EXIT; \
	for unit in $(PASCALSCRIPT_FRONTEND_UNITS); do \
	  $(PASCALSCRIPT_FRONTEND_CC) $(PASCALSCRIPT_FRONTEND_FLAGS) -I$(PASCALSCRIPT_FRONTEND_SDK)/src \
	    -MMD -MP -MF "$$objects/$$unit.d" -MT "$@" \
	    -c "$(PASCALSCRIPT_FRONTEND_ROOT)/$$unit.c" -o "$$objects/$$unit.o"; \
	done; \
	$(AR) rcs "$$objects/libziran-pascalscript.a" $(PASCALSCRIPT_FRONTEND_UNITS:%="$$objects/%.o"); \
	cat $(PASCALSCRIPT_FRONTEND_UNITS:%="$$objects/%.d") > "$$objects/pascalscript.d"; \
	cat "$$objects/libziran-pascalscript.a" > "$$archive"; \
	mv -f "$$archive" "$@"; \
	mv "$$objects/pascalscript.d" "$(PASCALSCRIPT_FRONTEND_DEPENDENCIES)"

-include $(PASCALSCRIPT_FRONTEND_DEPENDENCIES)
