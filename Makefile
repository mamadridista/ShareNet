# ─────────────────────────────────────────────────────────────────────────────
# Makefile  –  ShareNet Phase 2
# ─────────────────────────────────────────────────────────────────────────────

CXX      := g++
CXXFLAGS := -std=c++17 -Wall -Wextra -O2 -pthread

.PHONY: all server client clean

all: server client

server: server.cpp common/protocol.h common/chunk.h common/socket_utils.h
	$(CXX) $(CXXFLAGS) -o server server.cpp

client: client.cpp common/protocol.h common/chunk.h common/socket_utils.h
	$(CXX) $(CXXFLAGS) -o client client.cpp

clean:
	rm -f server client
	rm -rf shared_files downloads