# Runs the firmware's logic on a computer. See ../README.md.

SRC := ../../src
# The same cJSON the firmware uses, from PlatformIO. In WSL that is on the Windows side.
CJSON_DIR ?= $(firstword $(wildcard \
    $(HOME)/.platformio/packages/framework-espidf/components/json/cJSON \
    /mnt/c/Users/*/.platformio/packages/framework-espidf/components/json/cJSON))
ifeq ($(CJSON_DIR),)
$(error cJSON not found. Run "pio run" once, or pass CJSON_DIR=<folder with cJSON.c>)
endif

# Taken from the firmware build, so the tests can't drift away from it
NESTING := $(shell sed -n 's/.*\(CJSON_NESTING_LIMIT=[0-9]*\).*/\1/p' ../../CMakeLists.txt)

CFLAGS := -std=gnu17 -g -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -Werror -fsanitize=address,undefined -fno-sanitize-recover \
    -Ifakes -I$(SRC) -isystem $(CJSON_DIR) -D$(NESTING) -DCONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=1
TESTS := relay store main
HEADERS := $(wildcard fakes/*.h fakes/*/*.h $(SRC)/*.h) Makefile ../../CMakeLists.txt

test: $(TESTS:%=build/%)
	@failed=0; for t in $^; do echo "== $$t"; ./$$t || failed=1; done; \
	[ $$failed = 0 ] && echo "All tests passed" || { echo "Some tests failed"; exit 1; }

build/relay: test_relay.c $(SRC)/relay_controller.c fakes/fakes.c
build/store: test_store.c $(SRC)/routine_store.c fakes/fakes.c $(CJSON_DIR)/cJSON.c
build/store: LDFLAGS := -Wl,--wrap=fopen
build/main: test_main.c $(SRC)/main.c fakes/fakes.c

build/%: $(HEADERS)
	@mkdir -p build
	$(CC) $(CFLAGS) $(filter %.c,$^) $(LDFLAGS) -o $@

clean:
	rm -rf build

.PHONY: test clean
