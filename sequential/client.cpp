#include <iostream>
#include <string>
#include <queue>
#include <unordered_set>
#include <vector>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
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

// ---------- RapidJSON ParseException (your existing style) ----------
struct ParseException : std::runtime_error, rapidjson::ParseResult {
    ParseException(rapidjson::ParseErrorCode code, const char* msg, size_t offset)
        : std::runtime_error(msg), rapidjson::ParseResult(code, offset) {}
};

#define RAPIDJSON_PARSE_ERROR_NORETURN(code, offset) \
    throw ParseException(code, #code, offset)

// ---------- libcurl helpers ----------
string url_encode(CURL* curl, const string& input) {
    char* out = curl_easy_escape(curl, input.c_str(), (int)input.size());
    string s = out ? out : "";
    if (out) curl_free(out);
    return s;
}

size_t WriteCallback(void* contents, size_t size, size_t nmemb, string* output) {
    size_t totalSize = size * nmemb;
    output->append((char*)contents, totalSize);
    return totalSize;
}

string fetch_neighbors(CURL* curl, const string& node) {
    string url = SERVICE_URL + url_encode(curl, node);
    string response;

    if (debug) cout << "Sending request to: " << url << endl;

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
        cerr << "CURL error: " << curl_easy_strerror(res) << endl;
        return "{}";
    }

    if (debug) cout << "Response received: " << response << endl;
    return response;
}

vector<string> get_neighbors(const string& json_str) {
    vector<string> neighbors;
    Document doc;
    doc.Parse(json_str.c_str());

    if (doc.HasParseError()) {
        throw ParseException(doc.GetParseError(), "JSON parse error", doc.GetErrorOffset());
    }

    if (doc.HasMember("neighbors") && doc["neighbors"].IsArray()) {
        for (const auto& neighbor : doc["neighbors"].GetArray()) {
            neighbors.push_back(neighbor.GetString());
        }
    }
    return neighbors;
}

// ---------- BlockingQueue ----------
template <typename T>
class BlockingQueue {
public:
    void push(T item) {
        {
            lock_guard<mutex> lock(m_);
            if (closed_) return; // ignore pushes after close
            q_.push(std::move(item));
        }
        cv_.notify_one();
    }

    // Returns false when queue is closed and empty
    bool pop(T& out) {
        unique_lock<mutex> lock(m_);
        cv_.wait(lock, [&] { return closed_ || !q_.empty(); });

        if (q_.empty()) return false; // closed_ must be true here
        out = std::move(q_.front());
        q_.pop();
        return true;
    }

    void close() {
        {
            lock_guard<mutex> lock(m_);
            closed_ = true;
        }
        cv_.notify_all();
    }

    bool empty() const {
        lock_guard<mutex> lock(m_);
        return q_.empty();
    }

private:
    mutable mutex m_;
    condition_variable cv_;
    queue<T> q_;
    bool closed_ = false;
};

// ---------- Work item ----------
struct WorkItem {
    string node;
    int level;
};

// ---------- Parallel BFS ----------
vector<string> bfs_parallel(const string& start, int maxDepth, int numThreads) {
    BlockingQueue<WorkItem> workQ;

    unordered_set<string> visited;
    visited.reserve(100000);
    mutex visited_m;

    vector<string> result;
    result.reserve(100000);
    mutex result_m;

    atomic<int> activeWorkers{0};

    // seed
    {
        lock_guard<mutex> lock(visited_m);
        visited.insert(start);
    }
    workQ.push({start, 0});

    auto worker = [&]() {
        // Each thread gets its own CURL handle
        CURL* curl = curl_easy_init();
        if (!curl) {
            cerr << "Failed to initialize CURL in worker thread\n";
            return;
        }

        WorkItem item;
        while (workQ.pop(item)) {
            activeWorkers.fetch_add(1);

            // record node in results (thread-safe)
            {
                lock_guard<mutex> lock(result_m);
                result.push_back(item.node);
            }

            if (item.level < maxDepth) {
                try {
                    auto json = fetch_neighbors(curl, item.node);
                    auto nbrs = get_neighbors(json);

                    for (auto& nbr : nbrs) {
                        bool isNew = false;
                        {
                            lock_guard<mutex> lock(visited_m);
                            auto [it, inserted] = visited.insert(nbr);
                            isNew = inserted;
                        }
                        if (isNew) {
                            workQ.push({nbr, item.level + 1});
                        }
                    }
                } catch (const exception& e) {
                    cerr << "Error processing node: " << item.node << " : " << e.what() << "\n";
                    // You can choose to continue instead of killing the run
                }
            }

            activeWorkers.fetch_sub(1);

            // termination check: if no queued work and nobody active, close queue
            if (workQ.empty() && activeWorkers.load() == 0) {
                workQ.close();
            }
        }

        curl_easy_cleanup(curl);
    };

    vector<thread> threads;
    threads.reserve(numThreads);
    for (int i = 0; i < numThreads; i++) {
        threads.emplace_back(worker);
    }
    for (auto& t : threads) t.join();

    return result;
}

// ---------- main ----------
int main(int argc, char* argv[]) {
    if (argc != 3 && argc != 4) {
        cerr << "Usage: " << argv[0] << " <node_name> <depth> [num_threads]\n";
        cerr << "Example: " << argv[0] << " \"Tom Hanks\" 4 8\n";
        return 1;
    }

    string start_node = argv[1];
    int depth = 0;
    int numThreads = 8;

    try {
        depth = stoi(argv[2]);
        if (argc == 4) numThreads = stoi(argv[3]);
    } catch (...) {
        cerr << "Error: depth and num_threads must be integers.\n";
        return 1;
    }

    if (depth < 0 || numThreads <= 0) {
        cerr << "Error: depth must be >= 0 and num_threads must be > 0.\n";
        return 1;
    }

    // curl global init once
    curl_global_init(CURL_GLOBAL_DEFAULT);

    const auto startTime = chrono::steady_clock::now();

    auto nodes = bfs_parallel(start_node, depth, numThreads);
    for (auto& n : nodes) {
        cout << "- " << n << "\n";
    }

    const auto endTime = chrono::steady_clock::now();
    chrono::duration<double> elapsed = endTime - startTime;
    cout << "Time to crawl: " << elapsed.count() << "s\n";

    curl_global_cleanup();
    return 0;
}