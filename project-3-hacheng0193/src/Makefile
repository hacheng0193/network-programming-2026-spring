CXX := g++
CXXFLAGS := -std=c++14 -Wall -Wextra -pedantic

BOOST ?=

.PHONY: part1 part2 clean

part1: http_server console.cgi

part2: cgi_server.cpp
	$(CXX) $(CXXFLAGS) $(if $(BOOST),-I$(BOOST),) $< -o cgi_server.exe -lws2_32 -lwsock32

http_server: http_server.cpp
	$(CXX) $(CXXFLAGS) $< -o $@ -lpthread

console.cgi: console.cpp
	$(CXX) $(CXXFLAGS) $< -o $@ -lpthread

clean:
	rm -f *.o http_server console.cgi cgi_server.exe