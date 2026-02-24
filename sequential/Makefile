CXX=g++
CXXFLAGS=-O2 -std=c++17 -pthread -I ~/prgs/rapidjson/include
LDFLAGS=-lcurl

all: client

client: client.o
	$(CXX) $< -o $@ $(LDFLAGS) -pthread

clean:
	-rm -f client client.o