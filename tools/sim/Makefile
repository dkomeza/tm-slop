# Native build of the console for testing without hardware.
#   make            -> build/party_sim (ASan + UBSan)
#   make shots      -> PNG of every screen in build/shots/
#   make soak       -> hostile random input against the game core
ROOT := ../..
BUILD := build
CXX ?= g++
CC ?= gcc
SAN := -fsanitize=address,undefined -fno-omit-frame-pointer
CXXFLAGS := -std=c++17 -O1 -g -Wall -Wextra -Wshadow $(SAN)
CFLAGS := -std=c99 -O1 -g $(SAN)

SRCS := $(wildcard $(ROOT)/src/core/*.cpp) $(ROOT)/src/net/server.cpp main.cpp
HDRS := $(wildcard $(ROOT)/src/core/*.h) $(wildcard $(ROOT)/src/net/*.h) $(ROOT)/src/web/page_gz.h

$(BUILD)/party_sim: $(SRCS) $(HDRS) $(ROOT)/src/third_party/qrcodegen/qrcodegen.c
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -c $(ROOT)/src/third_party/qrcodegen/qrcodegen.c -o $(BUILD)/qrcodegen.o
	$(CXX) $(CXXFLAGS) $(SRCS) $(BUILD)/qrcodegen.o -o $@ -lpthread

$(ROOT)/src/web/page_gz.h: $(ROOT)/web/index.html $(ROOT)/tools/embed_page.py
	python3 $(ROOT)/tools/embed_page.py

shots: $(BUILD)/party_sim
	mkdir -p $(BUILD)/shots
	$(BUILD)/party_sim shots $(BUILD)/shots

soak: $(BUILD)/party_sim
	$(BUILD)/party_sim soak 240

clean:
	rm -rf $(BUILD)

.PHONY: shots soak clean
