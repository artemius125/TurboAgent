CFLAGS ?= -O2 -Wall -Wextra -std=gnu99
LDLIBS = -lm
ifeq ($(shell uname -s),Darwin)
LDLIBS += -framework Security -framework CoreFoundation
endif
SRC = main.c profile.c memory.c tools.c transport.c platform.c cJSON.c
PREFIX ?= $(HOME)/.local
turboagent: $(SRC) agent.h cJSON.h
	$(CC) $(CFLAGS) $(SRC) $(LDFLAGS) $(LDLIBS) -o $@
test: turboagent
	python3 tests/test.py
install: turboagent
	mkdir -p "$(PREFIX)/bin"
	install -m 755 turboagent "$(PREFIX)/bin/turboagent"
clean:
	rm -f turboagent
.PHONY: clean test install
