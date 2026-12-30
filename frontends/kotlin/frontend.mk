KOTLIN_FRONTEND_ROOT ?= src/compiler/frontends/kotlin
KOTLIN_FRONTEND_SDK ?= .
KOTLIN_FRONTEND_BUILD ?= $(BUILD_DIR)
KOTLIN_FRONTEND_CACHE ?= $(PROJECT_CACHE)
KOTLIN_FRONTEND_CC ?= $(CC)
KOTLIN_FRONTEND_FLAGS ?= -std=gnu11 -O2 -Wall -Wextra -DZIRAN_NATIVE
KOTLIN_FRONTEND_UNITS := parser script
KOTLIN_FRONTEND_SOURCES := $(KOTLIN_FRONTEND_UNITS:%=$(KOTLIN_FRONTEND_ROOT)/%.c)
KOTLIN_FRONTEND_ARCHIVE := $(KOTLIN_FRONTEND_BUILD)/libziran-kotlin.a
KOTLIN_FRONTEND_DEPENDENCIES := $(KOTLIN_FRONTEND_CACHE)/kotlin-headers.d
KOTLIN_FRONTEND_HEADERS := $(wildcard $(KOTLIN_FRONTEND_ROOT)/*.h $(KOTLIN_FRONTEND_ROOT)/*.inc)

$(KOTLIN_FRONTEND_ARCHIVE): $(KOTLIN_FRONTEND_SOURCES) $(KOTLIN_FRONTEND_HEADERS) $(KOTLIN_FRONTEND_ROOT)/frontend.mk $(COMPILER_HEADERS) $(ZX_HEADERS)
	@mkdir -p "$(KOTLIN_FRONTEND_BUILD)" "$(KOTLIN_FRONTEND_CACHE)"
	@set -e; objects=$$(mktemp -d "$(KOTLIN_FRONTEND_CACHE)/kotlin.XXXXXXXX"); \
	archive=$$(mktemp "$(@D)/.libziran-kotlin.XXXXXXXX"); \
	trap 'rm -rf "$$objects"; rm -f "$$archive"' EXIT; \
	for unit in $(KOTLIN_FRONTEND_UNITS); do \
	  $(KOTLIN_FRONTEND_CC) $(KOTLIN_FRONTEND_FLAGS) -I$(KOTLIN_FRONTEND_SDK)/src \
	    -MMD -MP -MF "$$objects/$$unit.d" -MT "$@" \
	    -c "$(KOTLIN_FRONTEND_ROOT)/$$unit.c" -o "$$objects/$$unit.o"; \
	done; \
	$(AR) rcs "$$objects/libziran-kotlin.a" $(KOTLIN_FRONTEND_UNITS:%="$$objects/%.o"); \
	cat $(KOTLIN_FRONTEND_UNITS:%="$$objects/%.d") > "$$objects/kotlin.d"; \
	cat "$$objects/libziran-kotlin.a" > "$$archive"; \
	mv -f "$$archive" "$@"; \
	mv "$$objects/kotlin.d" "$(KOTLIN_FRONTEND_DEPENDENCIES)"

-include $(KOTLIN_FRONTEND_DEPENDENCIES)
