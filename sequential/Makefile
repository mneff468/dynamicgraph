CXX=g++
CXXFLAGS=-O2 -std=c++17 -pthread -I ../external_rapidjson/include
LDFLAGS=-lcurl -pthread

all: seqclient parclient

seqclient: seqclient.o
	$(CXX) $< -o $@ $(LDFLAGS)

parclient: parclient.o
	$(CXX) $< -o $@ $(LDFLAGS)

seqclient.o: seqclient.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

parclient.o: parclient.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -f *.o seqclient parclient