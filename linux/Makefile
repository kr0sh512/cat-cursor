PREFIX ?= /usr/local
VERSION ?= 1.4.0
libdir = $(DESTDIR)$(PREFIX)/lib/cat-cursor
out = bin/release
packages = gtk+-wayland-3.0 gtk-layer-shell-0 epoxy libpipewire-0.3 json-c libevdev libudev libcanberra
native = app.c hypr.c niri.c buttons.c overlay.c
shared = $(addprefix ../windows/,Maths.cs Pose.cs Rig.cs Style.cs Follower.cs Toys.cs)
managed = CatCursor.dll CatCursor.runtimeconfig.json CatCursor.deps.json
CFLAGS ?= -O2

.PHONY: all install clean
all: $(out)/cat-cursor $(out)/libcatwayland.so $(out)/cat.frag $(out)/Sounds $(addprefix $(out)/,$(managed))

$(out):
	mkdir -p $@

$(out)/cat-cursor: cat-cursor | $(out)
	install -m755 $< $@

$(out)/Sounds: $(wildcard ../Sounds/*.wav) | $(out)
	mkdir -p $@
	install -m644 $^ $@/

targets = $(addprefix $(out)/,$(managed))
$(targets) &: CatCursor.csproj Program.cs $(shared) $(wildcard ../Languages/*.json) | $(out)
	DOTNET_CLI_TELEMETRY_OPTOUT=1 dotnet publish $< -c Release -o $(out) --self-contained false -p:NuGetAudit=false -p:Version=$(VERSION)

$(out)/libcatwayland.so: $(native) cat.h | $(out)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=gnu11 -Wall -Wextra -fPIC -shared $(LDFLAGS) -Wl,-z,defs -o $@ $(native) $$(pkg-config --cflags --libs $(packages)) -lm

$(out)/cat.frag: ../windows/cat.hlsl | $(out)
	glslc -x hlsl -fshader-stage=frag -fentry-point=fs -DCAT_OPENGL $< -o $(out)/cat.spv
	spirv-cross $(out)/cat.spv --version 430 --no-es --output $@

install: all
	install -d $(libdir)/Sounds $(DESTDIR)$(PREFIX)/bin
	install -m644 $(targets) $(out)/cat.frag $(out)/libcatwayland.so $(libdir)/
	install -m644 $(out)/Sounds/*.wav $(libdir)/Sounds/
	install -m755 $(out)/cat-cursor $(libdir)/
	ln -sf ../lib/cat-cursor/cat-cursor $(DESTDIR)$(PREFIX)/bin/cat-cursor
	install -Dm644 cat-cursor.desktop $(DESTDIR)$(PREFIX)/share/applications/cat-cursor.desktop
	install -Dm644 cat-cursor.svg $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/cat-cursor.svg

clean:
	rm -rf bin obj
