CXX = g++
CXXFLAGS = -Wall -Wextra -O2 -std=c++17
TARGETS = npshell np_simple npshell_demo

all: $(TARGETS)

npshell: npshell.cpp
	$(CXX) $(CXXFLAGS) -o $@ $<

np_simple: np_simple.cpp
	$(CXX) $(CXXFLAGS) -o $@ $<

npshell_demo: npshell_demo.cpp
	$(CXX) $(CXXFLAGS) -o $@ $<
clean:
	rm -f $(TARGETS)

.PHONY: all clean