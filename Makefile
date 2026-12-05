CC      ?= cc
CFLAGS  ?= -O2
CFLAGS  += -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
PREFIX  ?= /usr/local
SRC     := $(wildcard src/*.c)
UNAME   := $(shell uname -s)

ifeq ($(UNAME),Darwin)
  LDLIBS += -framework IOKit -framework CoreFoundation
  LDFLAGS += -Wl,-dead_strip
endif
LDLIBS += -lm

yoink: $(SRC) src/yoink.h
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(SRC) $(LDLIBS)

release: CFLAGS += -flto -DNDEBUG
release: yoink

install: yoink
	install -d $(DESTDIR)$(PREFIX)/bin
	install -m 755 yoink $(DESTDIR)$(PREFIX)/bin/yoink

clean:
	rm -f yoink

.PHONY: release install clean
