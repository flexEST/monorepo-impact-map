CXX ?= c++
CXXFLAGS ?= -O2 -std=c++17 -Wall -Wextra -Wpedantic
BIN ?= impact-map

.PHONY: all test clean
all: $(BIN)

$(BIN): impact.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< -o $@ $(LDFLAGS)

test: $(BIN)
	IMPACT_MAP_BIN="$(abspath $(BIN))" python3 -m unittest discover -s tests -v

clean:
	rm -f $(BIN)
