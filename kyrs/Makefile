CXX      = g++
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -pthread

all: server client

server: server.cpp common.h
	$(CXX) $(CXXFLAGS) server.cpp -o server -lrt

client: client.cpp common.h
	$(CXX) $(CXXFLAGS) client.cpp -o client -lrt

clean:
	rm -f server client
