CXX = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -pedantic
LIBS = -lboost_system

all: socks_server pj4.cgi socks_server_demo

socks_server: socks_server.cpp
	$(CXX) $(CXXFLAGS) socks_server.cpp -o socks_server $(LIBS)
pj4.cgi: console.cpp
	$(CXX) $(CXXFLAGS) $< -o $@ -lpthread
socks_server_demo: socks_server_demo.cpp
	$(CXX) $(CXXFLAGS) socks_server_demo.cpp -o socks_server_demo $(LIBS)	
clean:
	rm -f socks_server