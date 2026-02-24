#include <iostream>
#include <string>
#include <queue>
#include <unordered_set>
#include <vector>
#include <chrono>

#include <curl/curl.h>
#include <stdexcept>

#include "rapidjson/error/error.h"
#include "rapidjson/reader.h"
#include <rapidjson/document.h>

using namespace std;
using namespace rapidjson;

bool debug = false;
const string SERVICE_URL = "http://hollywood-graph-crawler.bridgesuncc.org/neighbors/";

size_t WriteCallback(void* contents, size_t size, size_t nmemb, string* output) {
    size_t totalSize = size * nmemb;
    output->append((char*)contents, totalSize);
    return totalSize;
}

string url_encode(CURL* curl, const string& input) {
    char* out = curl_easy_escape(curl, input.c_str(), (int)input.size());
    string s = out ? out : "";
    if (out) curl_free(out);
    return s;
}

string fetch_neighbors(CURL* curl, const string& node) {
    string url = SERVICE_URL + url_encode(curl, node);
    string response;

    if (debug) cout << "GET " << url << "\n";

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);

    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "User-Agent: C++-Client/1.0");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);

    CURLcode res = curl_easy_perform(curl);
    curl_slist_free_all(headers);

    if (res != CURLE_OK) {
        cerr << "CURL error: " << curl_easy_strerror(res) << "\n";
        return "{}";
    }
    return response;
}

vector<string> get_neighbors(const string& json_str) {
    vector<string> neighbors;
    Document doc;
    doc.Parse(json_str.c_str());

    if (doc.HasParseError()) {
        // PArsing fails return empty neighbors but keep program running
        return neighbors;
    }

    if (doc.HasMember("neighbors") && doc["neighbors"].IsArray()) {
        for (const auto& n : doc["neighbors"].GetArray()) {
            neighbors.push_back(n.GetString());
        }
    }
    return neighbors;
}

vector<string> bfs_sequential(const string& start, int maxDepth) {
    CURL* curl = curl_easy_init();
    if (!curl) throw runtime_error("Failed to init CURL");

    queue<pair<string,int>> q;
    unordered_set<string> visited;
    vector<string> result;

    visited.insert(start);
    q.push({start, 0});

    while (!q.empty()) {
        auto [node, level] = q.front();
        q.pop();

        result.push_back(node);

        if (level >= maxDepth) continue;

        auto json = fetch_neighbors(curl, node);
        auto nbrs = get_neighbors(json);

        for (auto& nbr : nbrs) {
            if (visited.insert(nbr).second) {
                q.push({nbr, level + 1});
            }
        }
    }

    curl_easy_cleanup(curl);
    return result;
}

int main(int argc, char* argv[]) {
    if (argc != 3) {
        cerr << "Usage: " << argv[0] << " <node_name> <depth>\n";
        cerr << "Example: " << argv[0] << " \"Tom Hanks\" 4\n";
        return 1;
    }

    string start_node = argv[1];
    int depth = 0;
    try {
        depth = stoi(argv[2]);
    } catch (...) {
        cerr << "Depth must be an integer.\n";
        return 1;
    }
    if (depth < 0) {
        cerr << "Depth must be >= 0.\n";
        return 1;
    }

    curl_global_init(CURL_GLOBAL_DEFAULT);

    auto t0 = chrono::steady_clock::now();
    auto nodes = bfs_sequential(start_node, depth);

    for (auto& n : nodes) cout << "- " << n << "\n";

    auto t1 = chrono::steady_clock::now();
    chrono::duration<double> elapsed = t1 - t0;
    cout << "Time to crawl: " << elapsed.count() << "s\n";

    curl_global_cleanup();
    return 0;
}