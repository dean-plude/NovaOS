CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra
UXTHEME := ../../userland/uxtheme
SOURCES := ../../userland/programs/msstyleinfo.c $(UXTHEME)/theme_model.c $(UXTHEME)/msstyles_resource.c
HEADERS := $(UXTHEME)/theme_model.h $(UXTHEME)/msstyles_resource.h
OUT ?= ../../build/msstyleinfo

.PHONY: all
all: $(OUT)

$(OUT): $(SOURCES) $(HEADERS)
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -I$(UXTHEME) $(CFLAGS) $(SOURCES) $(LDFLAGS) -o $@
