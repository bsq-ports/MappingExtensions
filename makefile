#!/bin/make
MAKEFLAGS += -j
.SILENT:

sinclude makefile.user

CXX := $(NDK)/toolchains/llvm/prebuilt/linux-x86_64/bin/clang++ --target=aarch64-linux-android26
CXXFLAGS := -std=c++26 -fPIC -ffunction-sections -fdata-sections -fvisibility=hidden -fdeclspec \
	-Wall -Wextra -DNEED_UNSAFE_CSHARP \
	-isystem extern/includes/libil2cpp/il2cpp/libil2cpp -isystem extern/includes/bs-cordl/include -isystem extern/includes/fmt/fmt/include \
	-isystem extern/includes -isystem extern/includes/libil2cpp/il2cpp/external/baselib/Include \
	-isystem extern/includes/libil2cpp/il2cpp/external/baselib/Platforms/Android/Include -DUNITY_2021 -DHAS_CODEGEN -DFMT_HEADER_ONLY
LDFLAGS = -static-libstdc++ -shared -Wl,--no-undefined,--gc-sections,--fatal-warnings \
	-Lextern/libs -lbeatsaber-hook -lsongcore -lflamingo -lpaper2_scotland2 -lsl2 -llog
ifdef BUILD_DEBUG
CXXFLAGS += -Og
LDFLAGS += -Og -g
else
CXXFLAGS += -O2
LDFLAGS += -O2 -s
endif
ifdef NDK
OBJDIR := .obj/$(shell $(CXX) -dumpmachine)
else
OBJDIR := .obj/unknown
ndk:
	$(error Android NDK path not set)
endif
FILES := src/main.cpp
OBJS := $(FILES:%=$(OBJDIR)/%.o)

qmod: MappingExtensions.qmod

libmappingextensions.so: $(OBJS) extern/libs/libflamingo.so | ndk
	@echo "[cxx $@]"
	$(CXX) $(OBJS) $(LDFLAGS) -o "$@"

extern/libs/libflamingo.so: | extern
	@if [ ! -f "$@" ]; then \
		curl --fail --silent --show-error --location 'https://github.com/QuestPackageManager/Flamingo/releases/download/v1.3.1/libflamingo.so' -o "$@.tmp" && \
		printf '%s  %s\n' 'abcc56510d337c6a4634709401e107836ea4c32d92085a87fe6f5223fe225340' "$@.tmp" | sha256sum --check --status && \
		mv "$@.tmp" "$@"; \
	fi

$(OBJDIR)/%.cpp.o: %.cpp extern makefile | ndk
	@echo "[cxx $(notdir $@)]"
	@mkdir -p "$(@D)"
	$(CXX) $(CXXFLAGS) -c "$<" -o "$@" -MMD -MP

.obj/mod.json: makefile
	@echo "[printf $(notdir $@)]"
	@mkdir -p "$(@D)"
	printf "{\n\
		\"\$$schema\": \"https://raw.githubusercontent.com/Lauriethefish/QuestPatcher.QMod/main/QuestPatcher.QMod/Resources/qmod.schema.json\",\n\
		\"_QPVersion\": \"1.2.0\",\n\
		\"modloader\": \"Scotland2\",\n\
		\"name\": \"Mapping Extensions\",\n\
		\"id\": \"MappingExtensions\",\n\
		\"author\": \"StackDoubleFlow, rxzz0, & rcelyte\",\n\
		\"version\": \"0.25.5\",\n\
		\"packageId\": \"com.beatgames.beatsaber\",\n\
		\"packageVersion\": \"%s\",\n\
		\"description\": \"This adds a host of new things you can do with your maps as a mapper, and allows you to play said maps as a player. Quest port for Beat Saber 1.45.3. Original PC mod by Kyle 1413, with Quest contributions from zoller27osu, StackDoubleFlow, rxzz0, and rcelyte.\",\n\
		\"coverImage\": \"cover.jpg\",\n\
		\"dependencies\": [\n\
			{\n\
				\"version\": \"^9.4.3\",\n\
				\"id\": \"beatsaber-hook\",\n\
				\"downloadIfMissing\": \"https://github.com/QuestPackageManager/beatsaber-hook/releases/download/v9.4.3/beatsaber-hook.qmod\"\n\
			}, {\n\
				\"version\": \"^4.8.0\",\n\
				\"id\": \"paper2_scotland2\",\n\
				\"downloadIfMissing\": \"https://github.com/Fernthedev/paperlog/releases/download/v4.8.0/paper2_scotland2.qmod\"\n\
			}, {\n\
				\"version\": \"^1.3.1\",\n\
				\"id\": \"flamingo\",\n\
				\"downloadIfMissing\": \"https://github.com/QuestPackageManager/Flamingo/releases/download/v1.3.1/flamingo.qmod\"\n\
			}, {\n\
				\"version\": \"^1.3.7\",\n\
				\"id\": \"songcore\",\n\
				\"downloadIfMissing\": \"https://github.com/raineio/Quest-SongCore/releases/download/v1.3.7/SongCore.qmod\"\n\
			}\n\
		],\n\
		\"lateModFiles\": [\"libmappingextensions.so\"]\n\
	}" "1.45.3_30054" > .obj/mod.json

MappingExtensions.qmod: cover.jpg LICENSE libmappingextensions.so .obj/mod.json
	@echo "[zip $@]"
	zip -j "$@" $^

extern: qpm.json
	@echo "[qpm restore]"
	qpm restore

clean:
	@echo "[cleaning]"
	rm -rf .obj/ extern/ include/ MappingExtensions.qmod libmappingextensions.so
	qpm clear || true

.PHONY: clean ndk qmod

sinclude $(FILES:%=$(OBJDIR)/%.d)
