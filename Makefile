.PHONY: m1 m2 m3 m4 test-local
LOCAL_CXX ?= clang++
CXXFLAGS ?= -std=c++20 -Wall -Wextra -Werror -O2 -Iinclude

m1:
	scripts/m1.sh
m2:
	scripts/m2.sh
m3:
	scripts/m3.sh
m4:
	scripts/m4.sh

test-local:
	@set -eu; \
	tmp=$$(mktemp -d /tmp/mdr-local.XXXXXX); \
	trap 'rm -rf "$$tmp"' EXIT; \
	set -x; \
	$(LOCAL_CXX) $(CXXFLAGS) src/book.cpp src/replay_main.cpp -o "$$tmp/replay"; \
	$(LOCAL_CXX) $(CXXFLAGS) src/book.cpp tests/fixtures_property.cpp -o "$$tmp/fixtures_property"; \
	$(LOCAL_CXX) $(CXXFLAGS) src/book.cpp tests/local_test.cpp -o "$$tmp/local_test"; \
	"$$tmp/fixtures_property"; \
	"$$tmp/local_test" "$$tmp/replay"
