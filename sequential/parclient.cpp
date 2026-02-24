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

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);

    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "User-Agent: C++-Client/1.0");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);

    CURLcode res = curl_easy_perform(curl);
    curl_slist_free_all(headers);

    if (res != CURLE_OK){
        return "{}";
    }
    return response;
}

vector<string> get_neighbors(const string& json_str) {
    vector<string> neighbors;
    Document doc;
    doc.Parse(json_str.c_str());

    if (doc.HasParseError()) return neighbors;

    if (doc.HasMember("neighbors") && doc["neighbors"].IsArray()) {
        for (const auto& n : doc["neighbors"].GetArray()) {
            neighbors.push_back(n.GetString());
        }
    }
    return neighbors;
}

template <typename T>
class BlockingQueue {
public:
    void push(T item) {
        {
            lock_guard<mutex> lock(m_);
            if (closed_) return;
            q_.push(std::move(item));
        }
        cv_.notify_one();
    }

    // false when closed and empty
    bool pop(T& out) {
        unique_lock<mutex> lock(m_);
        cv_.wait(lock, [&] { return closed_ || !q_.empty(); });

        if (q_.empty()) return false;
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

struct WorkItem {
    string node;
    int level;
};

vector<string> bfs_parallel(const string& start, int maxDepth, int numThreads) {
    BlockingQueue<WorkItem> workQ;

    unordered_set<string> visited;
    visited.reserve(200000);
    mutex visited_m;

    vector<string> result;
    result.reserve(200000);
    mutex result_m;

    atomic<int> active{0};

    {
        lock_guard<mutex> lock(visited_m);
        visited.insert(start);
    }
    workQ.push({start, 0});

    auto worker = [&]() {
        CURL* curl = curl_easy_init();
        if (!curl) return;

        WorkItem item;
        while (workQ.pop(item)) {
            active.fetch_add(1);

            // add to results
            {
                lock_guard<mutex> lock(result_m);
                result.push_back(item.node);
            }

            if (item.level < maxDepth) {
                auto json = fetch_neighbors(curl, item.node);
                auto nbrs = get_neighbors(json);

                for (auto& nbr : nbrs) {
                    bool isNew = false;
                    {
                        lock_guard<mutex> lock(visited_m);
                        isNew = visited.insert(nbr).second;
                    }
                    if (isNew) {
                        workQ.push({nbr, item.level + 1});
                    }
                }
            }

            active.fetch_sub(1);

            //if no queued work and nobody active, close queue
            if (workQ.empty() && active.load() == 0) {
                workQ.close();
            }
        }

        curl_easy_cleanup(curl);
    };

    vector<thread> threads;
    threads.reserve(numThreads);
    for (int i = 0; i < numThreads; i++) threads.emplace_back(worker);
    for (auto& t : threads) t.join();

    return result;
}

int main(int argc, char* argv[]) {
    if (argc != 4) {
        cerr << "Usage: " << argv[0] << " <node_name> <depth> <num_threads>\n";
        cerr << "Example: " << argv[0] << " \"Tom Hanks\" 4 8\n";
        return 1;
    }

    string start_node = argv[1];
    int depth = 0;
    int threads = 0;

    try {
        depth = stoi(argv[2]);
        threads = stoi(argv[3]);
    } catch (...) {
        cerr << "Depth and num_threads must be integers.\n";
        return 1;
    }

    if (depth < 0 || threads <= 0) {
        cerr << "Depth must be >= 0 and num_threads must be > 0.\n";
        return 1;
    }

    curl_global_init(CURL_GLOBAL_DEFAULT);

    auto t0 = chrono::steady_clock::now();
    auto nodes = bfs_parallel(start_node, depth, threads);

    for (auto& n : nodes) cout << "- " << n << "\n";

    auto t1 = chrono::steady_clock::now();
    chrono::duration<double> elapsed = t1 - t0;
    cout << "Time to crawl: " << elapsed.count() << "s\n";

    curl_global_cleanup();
    return 0;
}