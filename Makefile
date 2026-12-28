# EPZminer - construction du binaire et des deux bibliotheques RandomX.
#   make            : binaire build/epzminer + build/libepzminer_rxzmr.so + build/libepzminer_rxepic.so
#   make rx         : (re)construit uniquement les bibliotheques RandomX
#   make clean      : nettoie build/
#   make test       : auto-test RandomX + protocole
#   make package    : construit les archives mmpOS, HiveOS et Linux dans dist/
#   make windows    : construit epzminer.exe + DLL RandomX pour Windows x64 (MinGW-w64)
#   make package-windows : archive Windows x64 dans dist/ (apres make windows)
#   make stats      : statistiques GitHub (telechargements, vues, clones, etoiles)
#   make stats-pool : portefeuilles de frais sur les pools (Zecnero + Epic Cash)

CXX      ?= g++
CC       ?= gcc
CXXFLAGS ?= -O3 -DNDEBUG -std=c++17 -Wall -Wextra -pthread
LDFLAGS  ?= -pthread -ldl -Wl,-z,noexecstack
VERSION  := 1.0.2
PKG      := epzminer-$(VERSION)

SRC := src/util.cpp src/json.cpp src/log.cpp src/msr.cpp src/rx.cpp src/net.cpp src/core.cpp \
       src/donate.cpp src/stratum.cpp src/protocol.cpp src/api.cpp src/cli.cpp src/topology.cpp \
       src/platform_posix.cpp src/main.cpp
OBJ := $(patsubst src/%.cpp,build/obj/%.o,$(SRC))
DEP := $(OBJ:.o=.d)

RXLIB := build/libepzminer_rxzmr.so build/libepzminer_rxepic.so

.PHONY: all rx test clean package package-windows windows stats stats-pool

all: build/epzminer $(RXLIB)

build/obj:
	mkdir -p build/obj

build/obj/%.o: src/%.cpp | build/obj
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

build/epzminer: $(OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ) $(LDFLAGS)

RX_STAMP := build/.rx-built

rx: $(RX_STAMP)

# Une seule invocation du script construit les deux bibliotheques (pas de course
# entre cibles paralleles de make).
$(RX_STAMP): third_party/randomx-v1/src/randomx.h third_party/randomx-v2/src/randomx.h \
	third_party/randomx-v2/src/configuration.h third_party/overrides/epic/configuration.h \
	third_party/overrides/epic/aes_hash.cpp third_party/overrides/thp/allocator.cpp \
	scripts/build_randomx.sh | build/obj
	./scripts/build_randomx.sh
	touch $(RX_STAMP)

$(RXLIB): $(RX_STAMP)

test: all
	./build/epzminer --no-color --self-test --lib-dir build

clean:
	rm -rf build dist

package: all
	./scripts/package.sh
	./scripts/package-hiveos.sh
	./scripts/package-linux.sh

windows:
	./scripts/build_windows.sh

package-windows:
	./scripts/package-windows.sh

stats:
	./scripts/stats-github.sh

stats-pool:
	./scripts/stats-pool.sh

-include $(DEP)
