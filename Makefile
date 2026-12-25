# MSYS2 (UCRT64):  make CROSS=
# Linux:           make
CROSS ?= x86_64-w64-mingw32-
MPV   ?= mpv-dev
CFLAGS = -std=c11 -O2 -Wall -Wextra -municode -I$(MPV)/include

SRC = src/main.c src/library.c src/names.c src/subs.c src/images.c src/chsr.c src/chsr_link.c src/ui.c src/progress.c src/browser.c

chplayer.exe: $(SRC) app.res.o src/library.h src/names.h src/subs.h src/images.h src/chsr.h src/chsr_link.h src/ui.h src/progress.h src/browser.h
	$(CROSS)gcc $(CFLAGS) -o $@ $(SRC) app.res.o $(MPV)/libmpv.dll.a -mwindows -static-libgcc -s -lcomdlg32 -lshell32 -lgdi32 \
		-lole32 -luuid -lshlwapi -lwindowscodecs -lcomctl32 -ladvapi32

app.res.o: src/app.rc src/app.manifest src/app.ico
	$(CROSS)windres -I src $< $@

clean:
	rm -f chplayer.exe app.res.o
.PHONY: clean
