# This package exports one host parser; numeric.c is compiled into guest images.
JAVA_FRONTEND_ROOT ?= src/compiler/frontends/java
JAVA_FRONTEND_SDK ?= .
JAVA_FRONTEND_BUILD ?= $(BUILD_DIR)
JAVA_FRONTEND_CACHE ?= $(PROJECT_CACHE)
JAVA_FRONTEND_CC ?= $(CC)
JAVA_FRONTEND_FLAGS ?= -std=gnu11 -O2 -Wall -Wextra -DZIRAN_NATIVE
JAVA_FRONTEND_ARCHIVE := $(JAVA_FRONTEND_BUILD)/libziran-java.a
JAVA_FRONTEND_DEPENDENCIES := $(JAVA_FRONTEND_CACHE)/java-headers.d
JAVA_FRONTEND_HEADERS := $(wildcard $(JAVA_FRONTEND_ROOT)/*.h)

$(JAVA_FRONTEND_ARCHIVE): $(JAVA_FRONTEND_ROOT)/parser.c $(JAVA_FRONTEND_HEADERS) $(JAVA_FRONTEND_ROOT)/frontend.mk $(COMPILER_HEADERS) $(ZX_HEADERS)
	@mkdir -p "$(JAVA_FRONTEND_BUILD)" "$(JAVA_FRONTEND_CACHE)"
	@set -e; objects=$$(mktemp -d "$(JAVA_FRONTEND_CACHE)/java.XXXXXXXX"); \
	archive=$$(mktemp "$(@D)/.libziran-java.XXXXXXXX"); \
	trap 'rm -rf "$$objects"; rm -f "$$archive"' EXIT; \
	$(JAVA_FRONTEND_CC) $(JAVA_FRONTEND_FLAGS) -I$(JAVA_FRONTEND_SDK)/src \
	  -MMD -MP -MF "$$objects/java.d" -MT "$@" -c "$(JAVA_FRONTEND_ROOT)/parser.c" -o "$$objects/java.o"; \
	$(AR) rcs "$$objects/libziran-java.a" "$$objects/java.o"; \
	cat "$$objects/libziran-java.a" > "$$archive"; \
	mv -f "$$archive" "$@"; \
	mv "$$objects/java.d" "$(JAVA_FRONTEND_DEPENDENCIES)"

-include $(JAVA_FRONTEND_DEPENDENCIES)
