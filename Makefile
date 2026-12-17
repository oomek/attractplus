##
##
##  Attract-Mode frontend
##  Copyright (C) 2013-2026 Andrew Mickelson
##
##  This file is part of Attract-Mode.
##
##  Attract-Mode is free software: you can redistribute it and/or modify
##  it under the terms of the GNU General Public License as published by
##  the Free Software Foundation, either version 3 of the License, or
##  (at your option) any later version.
##
##  Attract-Mode is distributed in the hope that it will be useful,
##  but WITHOUT ANY WARRANTY; without even the implied warranty of
##  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
##  GNU General Public License for more details.
##
##  You should have received a copy of the GNU General Public License
##  along with Attract-Mode.  If not, see <http://www.gnu.org/licenses/>.
##
##
###############################
#
# BUILD CONFIGURATION OPTIONS:
#
# Uncomment the next line to enable the use of MMAL video decoder
#USE_MMAL=1
#
# By default, if FontConfig gets enabled we link against the system's expat
# library (because FontConfig uses expat too).  If FontConfig is not used
# then AM is statically linked to its own version of expat.
# Uncomment next line to always link to AM's version of expat.
#BUILD_EXPAT=1
#
# Uncomment next line for Windows static cross-compile build (mxe)
#WINDOWS_STATIC=1
#
# By default, AM on Windows is built as a GUI application, which
# does not allow for command line interactions at the Windows console.
# Uncomment the next line to build a console version of AM
# instead (Windows only)
#WINDOWS_CONSOLE=1
#
# Uncomment the next line(s) as appropriate to enable hardware video
# decoding on Linux (req FFmpeg >= 3.4)
#FE_HWACCEL_VAAPI=1
#FE_HWACCEL_VDPAU=1
#
###############################

#FE_DEBUG=1
#VERBOSE=1

.DEFAULT_GOAL := all

override FE_VERSION := v4.0.0-alpha

CC ?= gcc
CXX ?= g++
CFLAGS = $(EXTRA_CFLAGS)
STRIP ?= strip
PKG_CONFIG ?= pkg-config
AR ?= ar
ARFLAGS ?= rc
RM=rm -f
MD=mkdir -p
WINDRES=windres
CMAKE=cmake
LD=objcopy
B64FLAGS = -w0
OPEN_BRACE={
CLOSE_BRACE=}

CFLAGS += -DSQUSEDOUBLE
CFLAGS += -std=c++17

ifndef OPTIMIZE
OPTIMIZE=2
endif

STATIC ?= 1

ifndef VERBOSE
 SILENT=@
 CC_MSG = @echo Compiling $@...
 AR_MSG = @echo Archiving $@...
 EXE_MSG = @echo Creating executable: $@
 MAKEFLAGS += --no-print-directory
endif

ifneq ($(origin TOOLCHAIN),undefined)
override CC := $(TOOLCHAIN)-$(CC)
override CXX := $(TOOLCHAIN)-$(CXX)
override AR := $(TOOLCHAIN)-$(AR)
override CMAKE := $(TOOLCHAIN)-$(CMAKE)
override LD := $(TOOLCHAIN)-$(LD)
endif

ifneq ($(origin CROSS),undefined)
override STRIP := $(TOOLCHAIN)-$(STRIP)
override PKG_CONFIG := $(TOOLCHAIN)-$(PKG_CONFIG)
PKG_CONFIG_MXE=_$(subst .,_,$(TOOLCHAIN))
override PKG_CONFIG_MXE :=$(subst -,_,$(PKG_CONFIG_MXE))
override WINDRES := $(TOOLCHAIN)-$(WINDRES)
endif

# Debian packager doesn't set STRIP when crosscompiling
ifneq ($(DEB_HOST_GNU_TYPE),)
override STRIP := $(DEB_HOST_GNU_TYPE)-strip
endif

prefix ?= /usr/local
datarootdir=$(prefix)/share
datadir=$(datarootdir)
exec_prefix=$(prefix)
bindir=$(exec_prefix)/bin

DATA_PATH:=$(datadir)/attractplus/
EXE_BASE=attractplus
EXE_EXT=
OBJ_DIR_PREFIX ?= obj
SRC_DIR=src
EXTLIBS_DIR=extlibs
FE_FLAGS=
RES_DIR=$(OBJ_DIR)/resources
RES_FONTS_DIR=$(RES_DIR)/fonts
RES_IMGS_DIR=$(RES_DIR)/images
RES_LANGUAGE_DIR=$(RES_DIR)/language
RES_LANGUAGE_FILE=$(RES_LANGUAGE_DIR)/language.h
_DEP =\
	fe_base.hpp \
	fe_file.cpp \
	fe_color.hpp \
	fe_util.hpp \
	fe_util_sq.hpp \
	fe_info.hpp \
	fe_input.hpp \
	fe_romlist.hpp \
	scraper_base.hpp \
	scraper_xml.hpp \
	fe_settings.hpp \
	fe_core.hpp \
	fe_config.hpp \
	fe_animation.hpp \
	fe_grid.hpp \
	fe_presentable.hpp \
	fe_group.hpp \
	fe_transform.hpp \
	fe_renderer.hpp \
	fe_present.hpp \
	fe_model_3d.hpp \
	fe_sdl3_gpu.hpp \
	fe_glslang.hpp \
	fe_sprite.hpp \
	fe_sprite_legacy.hpp \
	fe_image.hpp \
	fe_sound.hpp \
	fe_music.hpp \
	fe_audio_fx.hpp \
	fe_audio_sdl.hpp \
	fe_resource_cache.hpp \
	fe_shader.hpp \
	fe_font.hpp \
	fe_overlay.hpp \
	fe_window.hpp \
	tp.hpp \
	fe_text.hpp \
	fe_listbox.hpp \
	fe_justify_text.hpp \
	fe_rectangle.hpp \
	fe_vm.hpp \
	fe_wizzard.hpp \
	fe_blend.hpp \
	fe_cache.hpp \
	path_cache.hpp \
	image_loader.hpp \
	base64.hpp \
	sqrat_array_wrapper.hpp \
	sq_ease.hpp \
	sq_math.hpp \
	sq_vec2.hpp \
	sqrat_regexp2.hpp \
	zip.hpp

_OBJ =\
	fe_base.o \
	fe_file.o \
	fe_color.o \
	fe_util.o \
	fe_util_sq.o \
	fe_cmdline.o \
	fe_info.o \
	fe_input.o \
	fe_romlist.o \
	fe_settings.o \
	fe_core.o \
	scraper_base.o \
	scraper_xml.o \
	scraper_general.o \
	scraper_net.o \
	scraper_gamesdb.o \
	scraper_screenscraper.o \
	fe_config.o \
	fe_animation.o \
	fe_presentable.o \
	fe_group.o \
	fe_renderer.o \
	fe_present.o \
	fe_model_3d.o \
	fe_sdl3_gpu.o \
	fe_glslang.o \
	fe_sprite.o \
	fe_sprite_legacy.o \
	fe_image.o \
	fe_sound.o \
	fe_music.o \
	fe_audio_fx.o \
	fe_audio_sdl.o \
	fe_resource_cache.o \
	fe_shader.o \
	fe_font.o \
	fe_font_stroke.o \
	clipper.engine.o \
	clipper.offset.o \
	fe_overlay.o \
	fe_window.o \
	tp.o \
	fe_text.o \
	fe_listbox.o \
	fe_justify_text.o \
	fe_rectangle.o \
	fe_vm.o \
	fe_wizzard.o \
	fe_blend.o \
	zip.o \
	fe_cache.o \
	path_cache.o \
	image_loader.o \
	base64.o \
	sqrat_array_wrapper.o \
	sq_ease.o \
	sq_math.o \
	sq_vec2.o \
	sqrat_regexp2.o \
	main.o

_RES =\
	resources/fonts/BarlowCJK.ttf \
	resources/fonts/Attract.ttf \
	resources/images/Logo.png \
	resources/images/Logo_Full_White.png

_LANGUAGE =\
	resources/language/cn.msg \
	resources/language/de.msg \
	resources/language/en.msg \
	resources/language/es.msg \
	resources/language/fr.msg \
	resources/language/it.msg \
	resources/language/jp.msg \
	resources/language/kr.msg \
	resources/language/tw.msg

#
# Backward compatibility with WINDOWS_STATIC
#

ifeq ($(WINDOWS_STATIC),1)
  STATIC=1
  FE_WINDOWS_COMPILE=1
endif

ifneq ($(FE_WINDOWS_COMPILE),1)
 #
 # Test OS to set some defaults
 #
 ifeq ($(OS),Windows_NT)
  #
  # Windows
  #
  FE_WINDOWS_COMPILE=1
 else
  UNAME = $(shell uname -a)
  ifeq ($(firstword $(filter Darwin,$(UNAME))),Darwin)
   FE_MACOSX_COMPILE=1
  endif
  ifeq ($(FE_MACOSX_COMPILE),1)
   #
   # Mac OS X
   #
   _DEP += fe_util_osx.hpp
   _OBJ += fe_util_osx.o
   override B64FLAGS = -b 0 -i
   LIBS += -framework Cocoa -framework Carbon -framework IOKit -framework CoreVideo
  else
  endif
 endif
endif

ROOT_DIR:=$(shell dirname $(realpath $(firstword $(MAKEFILE_LIST))))
CFLAGS += $(shell $(PKG_CONFIG) --cflags freetype2)

GLSLANG_OBJ_DIR = $(OBJ_DIR)/glslang
GLSLANG_LIB_DIR = $(GLSLANG_OBJ_DIR)/install/lib/
GLSLANG_TOKEN   = $(GLSLANG_OBJ_DIR)/.glslangok

SDL3_OBJ_DIR         = $(OBJ_DIR)/sdl3
SDL3_LIB_DIR         = $(SDL3_OBJ_DIR)/install/lib
SDL3_TOKEN           = $(SDL3_LIB_DIR)/libSDL3.a
SDL3_PKG_CONFIG_PATH = $(SDL3_LIB_DIR)/pkgconfig
SDL3_SOURCE_DIR      = $(SDL3_OBJ_DIR)/source
SDL3_SOURCE_TOKEN    = $(SDL3_OBJ_DIR)/source-patched
SDL3_PATCH           = $(EXTLIBS_DIR)/sdl3-present-wait.patch

SDL3_IMAGE_OBJ_DIR         = $(OBJ_DIR)/sdl3-image
SDL3_IMAGE_LIB_DIR         = $(SDL3_IMAGE_OBJ_DIR)/install/lib
SDL3_IMAGE_TOKEN           = $(SDL3_IMAGE_LIB_DIR)/libSDL3_image.a
SDL3_IMAGE_PKG_CONFIG_PATH = $(SDL3_IMAGE_LIB_DIR)/pkgconfig
SDL3_IMAGE_DOWNLOAD_TOKEN  = $(EXTLIBS_DIR)/.sdl3-image-vendordownloadeded

ifeq ($(FE_MACOSX_COMPILE),1)
  LIBS += -framework OpenGL
  LIBS += $(shell pkg-config --libs-only-L freetype2) -lfreetype
  LIBS += $(shell pkg-config --libs-only-L libjpeg) -ljpeg
else
  LIBS += -lfreetype
endif

ifneq ($(FE_WINDOWS_COMPILE),1)
 ifneq ($(FE_MACOSX_COMPILE),1)
  LIBS += -ldl -lGL -lpthread
 endif
else
 LIBS += -lopengl32 -lgdi32
 LIBS += -lopengl32 -lwinmm
 ifeq ($(STATIC),1)
  CFLAGS += -static
 endif
endif


ifeq ($(FE_WINDOWS_COMPILE),1)
 _DEP += attractplus.rc
 _OBJ += attractplus.res
 LIBS += -ldwmapi
 ifeq ($(WINDOWS_CONSOLE),1)
  CFLAGS += -mconsole
  FE_FLAGS += -DWINDOWS_CONSOLE
  EXE_BASE=attractplus-console
 else
  CFLAGS += -Wl,--subsystem,windows
 endif

 EXE_EXT = .exe
else
 CFLAGS += -DDATA_PATH=\"$(DATA_PATH)\"
endif

HEADERINFO_DEPS =

define pkg_exists
$(shell $(PKG_CONFIG) --exists $(1) 2>/dev/null && echo 1 || echo 0)
endef

#
# SDL3
#
CFLAGS += -I$(EXTLIBS_DIR)/sdl3/src/video/khronos
HAS_SDL3 := $(call pkg_exists,sdl3)
HAS_SDL3_IMAGE := $(call pkg_exists,sdl3-image)
# Windows presentation pacing requires AM+'s optional Vulkan backend patch.
ifeq ($(FE_WINDOWS_COMPILE),1)
  HAS_SDL3 := 0
endif
ifneq ($(HAS_SDL3_IMAGE),1)
  $(info sdl3-image will be built with AM+)
  HEADERINFO_DEPS += sdl3-image
else
  CFLAGS += $(shell $(PKG_CONFIG) --cflags sdl3-image)
  LIBS += $(shell $(PKG_CONFIG) --libs sdl3-image)
endif

# Don't rely on MXE various image libs, use vendored ones
SDL_IMAGE_VENDORED := OFF
ifneq ($(HAS_SDL3_IMAGE),1)
  ifeq ($(FE_WINDOWS_COMPILE),1)
    $(info Downloading sdl3-image vendored libs...)
    override SDL_IMAGE_VENDORED := ON
  endif
endif

ifneq ($(HAS_SDL3),1)
  $(info sdl3 will be built with AM+)
  ifeq ($(HAS_SDL3_IMAGE),1)
    HEADERINFO_DEPS += sdl3
  else
    sdl3-imagebuild: sdl3
  endif
else
  CFLAGS += $(shell $(PKG_CONFIG) --cflags sdl3)
  LIBS += $(shell $(PKG_CONFIG) --libs sdl3)
endif

ifeq ($(SDL_IMAGE_VENDORED),ON)
  sdl3-imagebuild: $(SDL3_IMAGE_DOWNLOAD_TOKEN)
endif

#
# glslang
#
ifeq ($(FE_WINDOWS_COMPILE),1)
  HAS_GLSLANG := 0
else
  GLSLANG_SYS_HEADER := $(firstword $(wildcard \
      /usr/include/glslang/Public/ResourceLimits.h \
      /usr/local/include/glslang/Public/ResourceLimits.h \
      /opt/homebrew/include/glslang/Public/ResourceLimits.h))
  HAS_GLSLANG := $(if $(GLSLANG_SYS_HEADER),1,0)
endif

ifneq ($(HAS_GLSLANG),1)
  $(info glslang will be built with AM+)
  CFLAGS += -I$(GLSLANG_OBJ_DIR)/install/include
  LIBS += -L$(GLSLANG_LIB_DIR) -lglslang -lMachineIndependent -lOSDependent -lSPIRV -lGenericCodeGen -lglslang-default-resource-limits
  HEADERINFO_DEPS += glslang
else
  $(info Using system glslang)
  LIBS += -lglslang -lMachineIndependent -lOSDependent -lSPIRV -lGenericCodeGen -lglslang-default-resource-limits
endif


ifneq ($(FE_WINDOWS_COMPILE),1)
 ifneq ($(FE_MACOSX_COMPILE),1)
  ifneq ($(shell $(PKG_CONFIG) --exists x11 xi xcursor xrandr && echo 1 || echo 0),1)
   $(error X11/XRandR development files are required through pkg-config)
  endif
 endif
endif

#
# Check whether optional libs should be enabled
#
ifeq ($(shell $(PKG_CONFIG) --exists libarchive && echo "1" || echo "0"), 1)
 USE_LIBARCHIVE=1
endif

ifeq ($(shell $(PKG_CONFIG) --exists libcurl && echo "1" || echo "0"), 1)
 USE_LIBCURL=1
endif

#
# Now process the various settings...
#
ifeq ($(FE_DEBUG),1)
 CFLAGS += -g -Wall
 FE_FLAGS += -DFE_DEBUG
else
 CFLAGS += -O$(OPTIMIZE) -DNDEBUG
endif

ifeq ($(USE_MMAL),1)
 FE_FLAGS += -DUSE_MMAL
endif

ifneq ($(FE_WINDOWS_COMPILE),1)
 ifneq ($(FE_MACOSX_COMPILE),1)
 LIBS += -lX11 -lXi -lXcursor -lXrandr
 endif
endif

ifeq ($(FE_HWACCEL_VAAPI),1)
 FE_FLAGS += -DFE_HWACCEL_VAAPI
endif

ifeq ($(FE_HWACCEL_VDPAU),1)
 FE_FLAGS += -DFE_HWACCEL_VDPAU
endif

ifeq ($(USE_LIBARCHIVE),1)
 FE_FLAGS += -DUSE_LIBARCHIVE
 PKG_CONFIG_LIBS += libarchive
 LIBS += -lz
else
 CFLAGS += -I$(EXTLIBS_DIR)/miniz
endif

ifeq ($(USE_LIBCURL),1)
 FE_FLAGS += -DUSE_LIBCURL
 PKG_CONFIG_LIBS += libcurl
 _DEP += fe_net.hpp
 _OBJ += fe_net.o
endif

PKG_CONFIG_LIBS += libavformat libavcodec libavutil libswscale libswresample
_DEP += media.hpp
_OBJ += media.o

ifeq ($(origin OBJ_DIR), undefined)
BUILD_OBJ_TAG :=
ifeq ($(FE_WINDOWS_COMPILE),1)
 ifneq ($(origin CROSS),undefined)
  BUILD_OBJ_TAG := windows-$(subst .,_,$(subst /,_,$(TOOLCHAIN)))
 else
  BUILD_OBJ_TAG := windows-native
 endif
else ifeq ($(FE_MACOSX_COMPILE),1)
 BUILD_OBJ_TAG := macos
else
 BUILD_OBJ_TAG := linux
endif
ifeq ($(STATIC),1)
 BUILD_OBJ_TAG := $(BUILD_OBJ_TAG)-static
else
 BUILD_OBJ_TAG := $(BUILD_OBJ_TAG)-shared
endif
ifeq ($(FE_HWACCEL_VAAPI),1)
 BUILD_OBJ_TAG := $(BUILD_OBJ_TAG)-vaapi
endif
ifeq ($(FE_HWACCEL_VDPAU),1)
 BUILD_OBJ_TAG := $(BUILD_OBJ_TAG)-vdpau
endif
OBJ_DIR := $(ROOT_DIR)/$(OBJ_DIR_PREFIX)-$(BUILD_OBJ_TAG)
endif

CFLAGS += -D__STDC_CONSTANT_MACROS -I$(RES_IMGS_DIR) -I$(RES_FONTS_DIR) -I$(RES_LANGUAGE_DIR)

ifeq ($(shell $(PKG_CONFIG) --libs $(PKG_CONFIG_LIBS) && echo "1" || echo "0"), 0)
  $(error pkg-config couldn't find some libraries, aborting)
endif
LIBS := $(LIBS) $(shell $(PKG_CONFIG) --libs $(PKG_CONFIG_LIBS))
CFLAGS := $(CFLAGS) $(shell $(PKG_CONFIG) --cflags $(PKG_CONFIG_LIBS))

# The torrent API always uses the pinned, static archive built with this toolchain.
LIBTORRENT_SRC := $(ROOT_DIR)/$(EXTLIBS_DIR)/libtorrent
LIBTORRENT_OBJ := $(OBJ_DIR)/libtorrent
LIBTORRENT_PREFIX := $(LIBTORRENT_OBJ)/install
LIBTORRENT_ARCHIVE := $(LIBTORRENT_PREFIX)/lib/libtorrent-rasterbar.a
LIBTORRENT_TOKEN := $(LIBTORRENT_PREFIX)/.installed
LIBTORRENT_PC := $(LIBTORRENT_PREFIX)/lib/pkgconfig/libtorrent-rasterbar.pc
LIBTORRENT_PATCH := $(ROOT_DIR)/util/win/libtorrent-mingw-random.patch
LIBTORRENT_LIBS = "$(LIBTORRENT_ARCHIVE)" $(filter-out -ltorrent-rasterbar,$(shell $(PKG_CONFIG) --libs "$(LIBTORRENT_PC)" zlib))
_OBJ += fe_torrent.o
$(OBJ_DIR)/fe_torrent.o: TARGET_CFLAGS = $$($(PKG_CONFIG) --cflags "$(LIBTORRENT_PC)")
$(OBJ_DIR)/fe_wizzard.o $(OBJ_DIR)/fe_torrent.o: $(SRC_DIR)/fe_torrent.hpp
$(OBJ_DIR)/fe_torrent.o: $(LIBTORRENT_TOKEN) $(SRC_DIR)/fe_torrent_content.hpp

ifneq ($(DEB_HOST_GNU_TYPE),)
 ifneq ($(DEB_BUILD_GNU_TYPE),$(DEB_HOST_GNU_TYPE))
  LIBTORRENT_CMAKE_FLAGS += -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_C_COMPILER="$(CC)" -DCMAKE_CXX_COMPILER="$(CXX)"
 endif
endif

EXE = $(EXE_BASE)$(EXE_EXT)

.PHONY: all
all: $(EXE)

ifeq ($(BUILD_EXPAT),1)
 CFLAGS += -I$(EXTLIBS_DIR)/expat
 EXPAT = $(OBJ_DIR)/libexpat.a
 ifneq ($(FE_WINDOWS_COMPILE),1)
  EXPAT_FLAGS = -DXML_DEV_URANDOM -DHAVE_MEMMOVE
 endif
else
 LIBS += -lexpat
 EXPAT =
endif

CFLAGS += -I$(EXTLIBS_DIR)/squirrel/include -I$(EXTLIBS_DIR)/sqrat/include -I$(EXTLIBS_DIR)/nowide -I$(EXTLIBS_DIR)/nvapi -I$(EXTLIBS_DIR)/rapidjson/include -I$(EXTLIBS_DIR)/cereal
SQUIRREL = $(OBJ_DIR)/libsquirrel.a $(OBJ_DIR)/libsqstdlib.a

# Our nowide "lib" is only needed on Windows systems
ifeq ($(FE_WINDOWS_COMPILE),1)
 SQUIRREL += $(OBJ_DIR)/libnowide.a
endif

OBJ = $(patsubst %,$(OBJ_DIR)/%,$(_OBJ))
DEP = $(patsubst %,$(SRC_DIR)/%,$(_DEP))
RES = $(patsubst %,$(OBJ_DIR)/%.h,$(_RES))

VER_TEMP  = $(subst -, ,$(if $(FE_VERSION_NUM_PART),v$(FE_VERSION_NUM_PART),$(FE_VERSION)))
VER_PARTS = $(subst ., ,$(word 1,$(VER_TEMP)))
VER_MAJOR = $(subst v,,$(word 1,$(VER_PARTS)))
VER_MINOR = $(word 2,$(VER_PARTS))
ifneq ($(word 3,$(VER_PARTS)),)
 VER_POINT = $(word 3,$(VER_PARTS))
else
 VER_POINT = 0
endif

# version macros
FE_FLAGS += -DFE_VERSION_MAJOR=$(VER_MAJOR) -DFE_VERSION_MINOR=$(VER_MINOR) -DFE_VERSION_POINT=$(VER_POINT)
FE_FLAGS += -DFE_VERSION_D='"$(FE_VERSION)"' -DFE_VERSION_NUM=$(VER_MAJOR)$(VER_MINOR)$(VER_POINT)

ifdef GITHUB_RUN_NUMBER
  FE_FLAGS += -DFE_BUILD_D='"( Build $(GITHUB_RUN_NUMBER) ) "'
  FE_FLAGS += -DFE_CACHE_VERSION_D=$(VER_MAJOR)$(VER_MINOR)$(VER_POINT)$(GITHUB_RUN_NUMBER)
else
  FE_FLAGS += -DFE_BUILD_D='""'
  FE_FLAGS += -DFE_CACHE_VERSION_D=$(VER_MAJOR)$(VER_MINOR)$(VER_POINT)
endif

$(OBJ_DIR)/attractplus.res: $(SRC_DIR)/attractplus.exe.manifest

$(OBJ_DIR)/%.res: $(SRC_DIR)/%.rc | $(OBJ_DIR)
	$(CC_MSG)
	$(SILENT)$(WINDRES) $(FE_FLAGS) $< -O coff -o $@

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.cpp $(DEP) $(RES) $(RES_LANGUAGE_FILE) | $(OBJ_DIR)
	$(CC_MSG)
	$(SILENT)$(CXX) -c -o $@ $< $(TARGET_CFLAGS) $(CFLAGS) $(FE_FLAGS)

CLIPPER_DIR = $(EXTLIBS_DIR)/clipper2
CLIPPER_HEADERS = $(wildcard $(CLIPPER_DIR)/include/clipper2/*.h)
$(OBJ_DIR)/fe_font.o $(OBJ_DIR)/fe_font_stroke.o: $(SRC_DIR)/fe_font_stroke.hpp
$(OBJ_DIR)/fe_font_stroke.o: $(CLIPPER_HEADERS)
$(OBJ_DIR)/fe_font_stroke.o: private CFLAGS += -I$(CLIPPER_DIR)/include
$(OBJ_DIR)/clipper.%.o: $(CLIPPER_DIR)/src/clipper.%.cpp $(CLIPPER_HEADERS) | $(OBJ_DIR)
	$(CC_MSG)
	$(SILENT)$(CXX) -c -o $@ $< $(CFLAGS) -I$(CLIPPER_DIR)/include

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.mm $(DEP) | $(OBJ_DIR)
	$(CC_MSG)
	$(SILENT)$(CC) -c -o $@ $< $(CFLAGS) $(FE_FLAGS)

.PRECIOUS: $(OBJ_DIR)/%.h
	$(info flags: $(CFLAGS) $(FE_FLAGS))
	$(info libs: $(LIBS))

$(OBJ_DIR)/%.h: % | $(RES_FONTS_DIR) $(RES_IMGS_DIR)
	$(info Converting $< to $@...)
	$(shell (echo 'const char* _binary_$(subst .,_,$(subst /,_,$<)) = "' ; base64 $(B64FLAGS) $< ; echo '";') | tr -d '\n' > $@)

$(EXE): $(OBJ) $(EXPAT) $(SQUIRREL)
	$(EXE_MSG)
	$(SILENT)$(CXX) -o $@ $^ $(CFLAGS) $(FE_FLAGS) $(LIBS) $(LIBTORRENT_LIBS)
ifneq ($(FE_DEBUG),1)
	$(SILENT)$(STRIP) $@
endif

ifneq ($(HAS_SDL3),1)
$(EXE): $(SDL3_TOKEN)
endif

.PHONY: wizzard-torrent-smoke
wizzard-torrent-smoke: $(OBJ_DIR)/wizzard-torrent-smoke$(EXE_EXT)
	$(SILENT)python3 util/tests/wizzard_torrent_smoke.py "$<"

$(OBJ_DIR)/wizzard-torrent-smoke.o: util/tests/wizzard_torrent_smoke.cpp $(DEP) | $(OBJ_DIR) $(EXE)
	$(CC_MSG)
	$(SILENT)$(CXX) -c -o $@ $< -I$(SRC_DIR) $(CFLAGS) $(FE_FLAGS)

$(OBJ_DIR)/wizzard-torrent-smoke$(EXE_EXT): $(OBJ_DIR)/wizzard-torrent-smoke.o $(filter-out $(OBJ_DIR)/main.o,$(OBJ)) $(EXPAT) $(SQUIRREL)
	$(EXE_MSG)
	$(SILENT)$(CXX) -o $@ $^ $(CFLAGS) $(FE_FLAGS) $(LIBS) $(LIBTORRENT_LIBS)

$(LIBTORRENT_TOKEN): $(wildcard $(LIBTORRENT_SRC)/CMakeLists.txt $(LIBTORRENT_SRC)/deps/try_signal/CMakeLists.txt) $(LIBTORRENT_PATCH) $(ROOT_DIR)/Makefile
	$(SILENT)test -f "$(LIBTORRENT_SRC)/deps/try_signal/CMakeLists.txt" || { echo "Initialize extlibs/libtorrent and its submodules: git submodule update --init --recursive extlibs/libtorrent" >&2; exit 1; }
	$(SILENT)$(MD) "$(LIBTORRENT_OBJ)"
	$(SILENT)$(CMAKE) -DSOURCE="$(LIBTORRENT_SRC)" -DDEST="$(LIBTORRENT_OBJ)/source" -P "$(ROOT_DIR)/$(EXTLIBS_DIR)/prepare-sdl3.cmake"
	$(SILENT)patch -d "$(LIBTORRENT_OBJ)/source" -p1 < "$(LIBTORRENT_PATCH)"
	$(SILENT)$(CMAKE) -S "$(LIBTORRENT_OBJ)/source" -B "$(LIBTORRENT_OBJ)/build" \
		-DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$(LIBTORRENT_PREFIX)" -DCMAKE_INSTALL_LIBDIR=lib \
		-DBUILD_SHARED_LIBS=OFF -DOPENSSL_USE_STATIC_LIBS=ON \
		-Dbuild_examples=OFF -Dbuild_tests=OFF -Dbuild_tools=OFF -Dpython-bindings=OFF $(LIBTORRENT_CMAKE_FLAGS)
	+$(SILENT)$(CMAKE) --build "$(LIBTORRENT_OBJ)/build" --config Release --target install
	$(SILENT)test -s "$(LIBTORRENT_ARCHIVE)" && test -s "$(LIBTORRENT_PC)"
	$(SILENT)$(PKG_CONFIG) --exists "$(LIBTORRENT_PC)" zlib
	$(SILENT)touch "$@"

.PHONY: headerinfo
.PHONY: clean
.PHONY: install
.PHONY: glslang glslangbuild

glslangbuild:
ifneq ("$(wildcard $(GLSLANG_TOKEN))","")
	$(info $@ is already built)
else
	$(info Building glslang...)
	$(SILENT)$(MD) $(GLSLANG_OBJ_DIR)
	$(SILENT)$(CMAKE) -S extlibs/glslang -B $(GLSLANG_OBJ_DIR) -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$(GLSLANG_OBJ_DIR)/install -DBUILD_SHARED_LIBS=FALSE -DGLSLANG_ENABLE_INSTALL=ON -DENABLE_GLSLANG_BINARIES=OFF -DENABLE_HLSL=OFF -DENABLE_OPT=OFF
	+$(SILENT)$(CMAKE) --build $(GLSLANG_OBJ_DIR) --config Release --target install
	touch $(GLSLANG_TOKEN)
endif

glslang: glslangbuild

$(SDL3_SOURCE_TOKEN): $(SDL3_PATCH) $(EXTLIBS_DIR)/prepare-sdl3.cmake $(EXTLIBS_DIR)/sdl3/CMakeLists.txt $(EXTLIBS_DIR)/sdl3/src/gpu/vulkan/SDL_gpu_vulkan.c
	$(SILENT)$(MD) $(SDL3_OBJ_DIR)
	$(SILENT)$(CMAKE) -DSOURCE="$(abspath $(EXTLIBS_DIR)/sdl3)" -DDEST="$(SDL3_SOURCE_DIR)" -P $(EXTLIBS_DIR)/prepare-sdl3.cmake
	$(SILENT)cd "$(SDL3_SOURCE_DIR)" && patch -p1 < "$(abspath $(SDL3_PATCH))"
	$(SILENT)touch $@

$(SDL3_TOKEN): $(SDL3_SOURCE_TOKEN)
	$(info Building sdl3...)
	$(SILENT)$(CMAKE) -S $(SDL3_SOURCE_DIR) -B $(SDL3_OBJ_DIR)/build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$(SDL3_OBJ_DIR)/install -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_TEST_LIBRARY=OFF
	+$(SILENT)$(CMAKE) --build $(SDL3_OBJ_DIR)/build --config Release --target install

sdl3build: $(SDL3_TOKEN)

sdl3: sdl3build
	$(eval override CFLAGS := $(shell PKG_CONFIG_PATH$(PKG_CONFIG_MXE)="$(SDL3_PKG_CONFIG_PATH):${PKG_CONFIG_PATH}" $(PKG_CONFIG) --cflags $@) $(CFLAGS))
	$(eval override LIBS := $(filter-out -lSDL3,$(LIBS)) $(subst -lSDL3,$(SDL3_TOKEN),$(shell PKG_CONFIG_PATH$(PKG_CONFIG_MXE)="$(SDL3_PKG_CONFIG_PATH):${PKG_CONFIG_PATH}" $(PKG_CONFIG) --libs $@)))

$(SDL3_IMAGE_DOWNLOAD_TOKEN):
	$(SILENT)$(EXTLIBS_DIR)/sdl3-image/external/download.sh
	$(SILENT)touch $@

sdl3-imagebuild:
ifneq ("$(wildcard $(SDL3_IMAGE_TOKEN))","")
	$(info $@ is already built)
else
	$(info Building sdl3-image...)
	$(info $(SDL3_LIB_DIR)/cmake/SDL3)
	$(SILENT)$(MD) $(SDL3_IMAGE_OBJ_DIR)
	$(SILENT)$(CMAKE) -S $(EXTLIBS_DIR)/sdl3-image -B $(SDL3_IMAGE_OBJ_DIR) -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$(SDL3_IMAGE_OBJ_DIR)/install -DBUILD_SHARED_LIBS=OFF -DSDLIMAGE_TESTS=OFF -DSDLIMAGE_SAMPLES=OFF -DSDL3_DIR=$(SDL3_LIB_DIR)/cmake/SDL3 -DSDLIMAGE_VENDORED=$(SDL_IMAGE_VENDORED) $(SDL_IMAGE_CMAKE_FLAGS)
	+$(SILENT)$(CMAKE) --build $(SDL3_IMAGE_OBJ_DIR) --config Release --target install
endif

sdl3-image: sdl3-imagebuild
	$(eval override CFLAGS += $(shell PKG_CONFIG_PATH$(PKG_CONFIG_MXE)="$(SDL3_PKG_CONFIG_PATH):$(SDL3_IMAGE_PKG_CONFIG_PATH):${PKG_CONFIG_PATH}" $(PKG_CONFIG) --cflags $@) $(CFLAGS))
	$(eval override LIBS   += $(shell PKG_CONFIG_PATH$(PKG_CONFIG_MXE)="$(SDL3_PKG_CONFIG_PATH):$(SDL3_IMAGE_PKG_CONFIG_PATH):${PKG_CONFIG_PATH}" $(PKG_CONFIG) --libs $@) $(LIBS))

# .WAIT is supported from make 4.4, not yet standard sadly. So the all target appreared
#$(OBJ_DIR) : headerinfo
$(OBJ_DIR): | headerinfo
	$(MD) $@

$(RES_FONTS_DIR): $(OBJ_DIR)
	$(MD) $@

$(RES_IMGS_DIR): $(OBJ_DIR)
	$(MD) $@

$(RES_LANGUAGE_DIR): $(OBJ_DIR)
	$(MD) $@

$(RES_LANGUAGE_FILE): $(_LANGUAGE) $(RES_LANGUAGE_DIR)
	$(info Converting $(RES_LANGUAGE_FILE)...)
	$(shell (echo 'const std::map<const char*, const char*> _binary_languages = $(OPEN_BRACE)') > $(RES_LANGUAGE_FILE))
	$(foreach f,$(_LANGUAGE),$(shell (echo '$(OPEN_BRACE) "$(word 3,$(subst ., ,$(subst /, ,$f)));$(subst #@,,$(shell (sed 1q $f)))", "$(shell base64 $(B64FLAGS) $f)" $(CLOSE_BRACE),' >> $(RES_LANGUAGE_FILE))))
	$(shell (echo '$(CLOSE_BRACE);') >> $(RES_LANGUAGE_FILE))

# sdl3_image depends on sdl3
headerinfo: $(HEADERINFO_DEPS)
	$(info flags: $(CFLAGS) $(FE_FLAGS))
	$(info libs: $(LIBS))

#
# Expat Library
#
EXPAT_OBJ_DIR = $(OBJ_DIR)/expat

EXPATOBJS = \
	$(EXPAT_OBJ_DIR)/xmlparse.o \
	$(EXPAT_OBJ_DIR)/xmlrole.o \
	$(EXPAT_OBJ_DIR)/xmltok.o

$(OBJ_DIR)/libexpat.a: $(EXPATOBJS) | $(EXPAT_OBJ_DIR)
	$(AR_MSG)
	$(SILENT)$(AR) $(ARFLAGS) $@ $(EXPATOBJS)

$(EXPAT_OBJ_DIR)/%.o: $(EXTLIBS_DIR)/expat/%.c | $(EXPAT_OBJ_DIR)
	$(CC_MSG)
	$(SILENT)$(CC) -c $< -o $@ $(CFLAGS) $(EXPAT_FLAGS)

$(EXPAT_OBJ_DIR):
	$(MD) $@

#
# Squirrel Library
#
SQUIRREL_FLAGS = -fno-exceptions -fno-rtti -fno-strict-aliasing
SQUIRREL_OBJ_DIR = $(OBJ_DIR)/squirrel

SQUIRRELOBJS= \
	$(SQUIRREL_OBJ_DIR)/sqapi.o \
	$(SQUIRREL_OBJ_DIR)/sqbaselib.o \
	$(SQUIRREL_OBJ_DIR)/sqfuncstate.o \
	$(SQUIRREL_OBJ_DIR)/sqdebug.o \
	$(SQUIRREL_OBJ_DIR)/sqlexer.o \
	$(SQUIRREL_OBJ_DIR)/sqobject.o \
	$(SQUIRREL_OBJ_DIR)/sqcompiler.o \
	$(SQUIRREL_OBJ_DIR)/sqstate.o \
	$(SQUIRREL_OBJ_DIR)/sqtable.o \
	$(SQUIRREL_OBJ_DIR)/sqmem.o \
	$(SQUIRREL_OBJ_DIR)/sqvm.o \
	$(SQUIRREL_OBJ_DIR)/sqclass.o

$(OBJ_DIR)/libsquirrel.a: $(SQUIRRELOBJS) | $(SQUIRREL_OBJ_DIR)
	$(AR_MSG)
	$(SILENT)$(AR) $(ARFLAGS) $@ $(SQUIRRELOBJS)

$(SQUIRREL_OBJ_DIR)/%.o: $(EXTLIBS_DIR)/squirrel/squirrel/%.cpp | $(SQUIRREL_OBJ_DIR)
	$(CC_MSG)
	$(SILENT)$(CXX) -c $< -o $@ $(CFLAGS) $(SQUIRREL_FLAGS)

$(SQUIRREL_OBJ_DIR):
	$(MD) $@

#
# Squirrel libsqstdlib
#
SQSTDLIB_OBJ_DIR = $(OBJ_DIR)/sqstdlib

SQSTDLIBOBJS= \
	$(SQSTDLIB_OBJ_DIR)/sqstdblob.o \
	$(SQSTDLIB_OBJ_DIR)/sqstdio.o \
	$(SQSTDLIB_OBJ_DIR)/sqstdstream.o \
	$(SQSTDLIB_OBJ_DIR)/sqstdmath.o \
	$(SQSTDLIB_OBJ_DIR)/sqstdstring.o \
	$(SQSTDLIB_OBJ_DIR)/sqstdaux.o \
	$(SQSTDLIB_OBJ_DIR)/sqstdsystem.o \
	$(SQSTDLIB_OBJ_DIR)/sqstdrex.o

$(OBJ_DIR)/libsqstdlib.a: $(SQSTDLIBOBJS) | $(SQSTDLIB_OBJ_DIR)
	$(AR_MSG)
	$(SILENT)$(AR) $(ARFLAGS) $@ $(SQSTDLIBOBJS)

$(SQSTDLIB_OBJ_DIR)/%.o: $(EXTLIBS_DIR)/squirrel/sqstdlib/%.cpp | $(SQSTDLIB_OBJ_DIR)
	$(CC_MSG)
	$(SILENT)$(CXX) -c $< -o $@ $(CFLAGS) $(SQUIRREL_FLAGS)

$(SQSTDLIB_OBJ_DIR):
	$(MD) $@

#
# Nowide
#
NOWIDE_OBJ_DIR = $(OBJ_DIR)/nowidelib

NOWIDEOBJS= \
	$(NOWIDE_OBJ_DIR)/iostream.o \
	$(NOWIDE_OBJ_DIR)/filebuf.o \
	$(NOWIDE_OBJ_DIR)/cstdio.o \
	$(NOWIDE_OBJ_DIR)/cstdlib.o \
	$(NOWIDE_OBJ_DIR)/console_buffer.o \
	$(NOWIDE_OBJ_DIR)/stat.o

$(OBJ_DIR)/libnowide.a: $(NOWIDEOBJS) | $(NOWIDE_OBJ_DIR)
	$(AR_MSG)
	$(SILENT)$(AR) $(ARFLAGS) $@ $(NOWIDEOBJS)

$(NOWIDE_OBJ_DIR)/%.o: $(EXTLIBS_DIR)/nowide/%.cpp | $(NOWIDE_OBJ_DIR)
	$(CC_MSG)
	$(SILENT)$(CXX) -c $< -o $@ $(CFLAGS)

$(NOWIDE_OBJ_DIR):
	$(MD) $@

$(DATA_PATH):
	$(MD) -p $(DESTDIR)$@

install: $(DATA_PATH)
	install -D $(EXE) $(DESTDIR)$(bindir)/$(EXE)
	mkdir -p $(DESTDIR)$(DATA_PATH)
	cp -r core/. $(DESTDIR)$(DATA_PATH)
	python3 util/core-content.py bundle $(DESTDIR)$(DATA_PATH)

smallclean:
	-$(RM) $(OBJ_DIR)/*.o *~ $(RES_FONTS_DIR)/*.h $(RES_IMGS_DIR)/*.h $(RES_LANGUAGE_DIR)/*.h

clean:
	-$(RM) -r $(OBJ_DIR)/*.o $(EXPAT_OBJ_DIR)/*.o $(SQUIRREL_OBJ_DIR)/*.o $(SQSTDLIB_OBJ_DIR)/*.o $(AUDIO_OBJ_DIR)/*.o $(NOWIDE_OBJ_DIR)/*.o $(OBJ_DIR)/*.a $(OBJ_DIR)/*.res $(GLSLANG_OBJ_DIR)/* $(GLSLANG_TOKEN) $(SDL3_OBJ_DIR)/* $(SDL3_IMAGE_OBJ_DIR)/* $(RES_FONTS_DIR)/*.h $(RES_IMGS_DIR)/*.h $(RES_LANGUAGE_DIR)/*.h *~ $(SDL3_IMAGE_DOWNLOAD_TOKEN)
	-git -C extlibs/sdl3-image submodule deinit -f --all
