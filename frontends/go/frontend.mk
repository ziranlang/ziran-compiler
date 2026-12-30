GO_FRONTEND_ROOT ?= src/compiler/frontends/go
GO_FRONTEND_SDK ?= .
GO_FRONTEND_BUILD ?= $(BUILD_DIR)
GO_FRONTEND_CACHE ?= $(PROJECT_CACHE)
GO_FRONTEND_CC ?= $(CC)
GO_FRONTEND_FLAGS ?= -std=gnu11 -O2 -Wall -Wextra -DZIRAN_NATIVE
GO_FRONTEND_UNITS := parser
GO_FRONTEND_SOURCES := $(GO_FRONTEND_UNITS:%=$(GO_FRONTEND_ROOT)/%.c)
GO_FRONTEND_ARCHIVE := $(GO_FRONTEND_BUILD)/libziran-go.a
GO_FRONTEND_DEPENDENCIES := $(GO_FRONTEND_CACHE)/go-headers.d
GO_FRONTEND_HEADERS := $(wildcard $(GO_FRONTEND_ROOT)/*.h $(GO_FRONTEND_ROOT)/*.inc)

$(GO_FRONTEND_ARCHIVE): $(GO_FRONTEND_SOURCES) $(GO_FRONTEND_HEADERS) $(GO_FRONTEND_ROOT)/frontend.mk $(COMPILER_HEADERS) $(ZX_HEADERS)
	@mkdir -p "$(GO_FRONTEND_BUILD)" "$(GO_FRONTEND_CACHE)"
	@set -e; objects=$$(mktemp -d "$(GO_FRONTEND_CACHE)/go.XXXXXXXX"); \
	archive=$$(mktemp "$(@D)/.libziran-go.XXXXXXXX"); \
	trap 'rm -rf "$$objects"; rm -f "$$archive"' EXIT; \
	for unit in $(GO_FRONTEND_UNITS); do \
	  $(GO_FRONTEND_CC) $(GO_FRONTEND_FLAGS) -I$(GO_FRONTEND_SDK)/src \
	    -MMD -MP -MF "$$objects/$$unit.d" -MT "$@" \
	    -c "$(GO_FRONTEND_ROOT)/$$unit.c" -o "$$objects/$$unit.o"; \
	done; \
	$(AR) rcs "$$objects/libziran-go.a" $(GO_FRONTEND_UNITS:%="$$objects/%.o"); \
	cat $(GO_FRONTEND_UNITS:%="$$objects/%.d") > "$$objects/go.d"; \
	cat "$$objects/libziran-go.a" > "$$archive"; \
	mv -f "$$archive" "$@"; \
	mv "$$objects/go.d" "$(GO_FRONTEND_DEPENDENCIES)"

-include $(GO_FRONTEND_DEPENDENCIES)
