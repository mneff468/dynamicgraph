Parallel Graph Traversal with Web API (Blocking Queue)

This project performs a breadth-first search (BFS) over an actor/movie graph using a web API:

http://hollywood-graph-crawler.bridgesuncc.org/neighbors/<node>

Two versions:
- sequential : single-threaded BFS
- parallel   : multi-threaded BFS using a blocking queue + worker threads

Depemds on
- g++
- libcurl
- RapidJSON (headers)

This repo expects RapidJSON at:
`../external_rapidjson/include`

Build

Sequential:
cd sequential
make