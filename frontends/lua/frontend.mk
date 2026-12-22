# This package exports the Lua host frontend: lexing, parsing, module loading and lowering.
LUA_FRONTEND_ROOT ?= src/compiler/frontends/lua
LUA_FRONTEND_SDK ?= .
LUA_FRONTEND_BUILD ?= $(BUILD_DIR)
LUA_FRONTEND_CACHE ?= $(PROJECT_CACHE)
LUA_FRONTEND_CC ?= $(CC)
LUA_FRONTEND_FLAGS ?= -std=gnu11 -O2 -Wall -Wextra -DZIRAN_NATIVE
LUA_FRONTEND_UNITS := lexer parser modules lower
LUA_FRONTEND_SOURCES := $(LUA_FRONTEND_UNITS:%=$(LUA_FRONTEND_ROOT)/%.c)
LUA_FRONTEND_ARCHIVE := $(LUA_FRONTEND_BUILD)/libziran-lua.a
LUA_FRONTEND_DEPENDENCIES := $(LUA_FRONTEND_CACHE)/lua-headers.d
LUA_FRONTEND_HEADERS := $(wildcard $(LUA_FRONTEND_ROOT)/*.h $(LUA_FRONTEND_ROOT)/*.inc)

$(LUA_FRONTEND_ARCHIVE): $(LUA_FRONTEND_SOURCES) $(LUA_FRONTEND_HEADERS) $(LUA_FRONTEND_ROOT)/frontend.mk $(COMPILER_HEADERS) $(ZX_HEADERS)
	@mkdir -p "$(LUA_FRONTEND_BUILD)" "$(LUA_FRONTEND_CACHE)"
	@set -e; objects=$$(mktemp -d "$(LUA_FRONTEND_CACHE)/lua.XXXXXXXX"); \
	archive=$$(mktemp "$(@D)/.libziran-lua.XXXXXXXX"); \
	trap 'rm -rf "$$objects"; rm -f "$$archive"' EXIT; \
	for unit in $(LUA_FRONTEND_UNITS); do \
	  $(LUA_FRONTEND_CC) $(LUA_FRONTEND_FLAGS) -I$(LUA_FRONTEND_SDK)/src \
	    -MMD -MP -MF "$$objects/$$unit.d" -MT "$@" \
	    -c "$(LUA_FRONTEND_ROOT)/$$unit.c" -o "$$objects/$$unit.o"; \
	done; \
	$(AR) rcs "$$objects/libziran-lua.a" $(LUA_FRONTEND_UNITS:%="$$objects/%.o"); \
	cat $(LUA_FRONTEND_UNITS:%="$$objects/%.d") > "$$objects/lua.d"; \
	cat "$$objects/libziran-lua.a" > "$$archive"; \
	mv -f "$$archive" "$@"; \
	mv "$$objects/lua.d" "$(LUA_FRONTEND_DEPENDENCIES)"

-include $(LUA_FRONTEND_DEPENDENCIES)
