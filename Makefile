# Real88 unified kext build
.PHONY: all build kext test clean

all: build

build:
	python3 kext/build.py

kext: build

test: build
	python3 kext/verify_bundle.py
	python3 tests/test_core_api_layout.py
	clang++ -std=c++17 -O2 -Wall -Wextra -fsanitize=address,undefined tests/test_bt_frag_seq.cpp -o build/test_bt_frag_seq
	./build/test_bt_frag_seq

clean:
	rm -rf build dist
