CXX = g++
CXXFLAGS = -Wall -Wextra -O2 -std=c++17
TARGETS = np_single_proc np_multi_proc

all: $(TARGETS)

np_single_proc: np_single_proc.cpp
	$(CXX) $(CXXFLAGS) -o $@ $<

np_multi_proc: np_multi_proc.cpp
	$(CXX) $(CXXFLAGS) -o $@ $<
clean:
	rm -f $(TARGETS)

.PHONY: all clean