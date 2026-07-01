CXX      := g++
CXXFLAGS := -std=c++17 -Wall -Wextra -O2 -pthread
SFML     := -lsfml-graphics -lsfml-window -lsfml-system -lsfml-audio
LDFLAGS  := $(SFML) -lrt

SRC_DIR  := .
SHARED   := shared/common.h shared/actions.h shared/constants.h \
            shared/entity.h shared/ipc.h shared/shared_state.h shared/weapons.h

all: bin/arbiter bin/hip bin/asp

bin:
	mkdir -p bin

bin/arbiter: arbiter/arbiter.cpp $(SHARED) | bin
	$(CXX) $(CXXFLAGS) -I./shared arbiter/arbiter.cpp -o bin/arbiter $(LDFLAGS)

bin/hip: hip/hip.cpp $(SHARED) | bin
	$(CXX) $(CXXFLAGS) -I./shared hip/hip.cpp -o bin/hip $(LDFLAGS)

bin/asp: asp/asp.cpp $(SHARED) | bin
	$(CXX) $(CXXFLAGS) -I./shared asp/asp.cpp -o bin/asp $(LDFLAGS)

clean:
	rm -rf bin/arbiter bin/hip bin/asp bin

test: bin/arbiter bin/hip bin/asp
	./bin/arbiter --self-test

rebuild: clean all

.PHONY: all clean test rebuild
