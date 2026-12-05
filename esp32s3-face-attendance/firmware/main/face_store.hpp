#pragma once
#include <mutex>
#include <string>
#include <vector>

// Face database kept in PSRAM and persisted to a file on the FATFS "storage"
// partition. Several samples (embeddings) can belong to one person. The
// embeddings are L2-normalised, so cosine similarity == dot product.
class FaceStore {
public:
    static constexpr int NAME_LEN = 32;

    ~FaceStore();
    bool init(const char *path, int feat_len, int max_feats);

    // Names come from the console, URLs and folder names: spaces become '_',
    // characters that break the UART/JSON/URL formats are dropped, length is capped.
    static std::string sanitize(const std::string &in);

    bool add(const std::string &name, const float *feat); // appends and persists
    int remove_person(const std::string &name);           // returns number of samples removed
    void clear();
    int count();                                          // samples
    std::vector<std::pair<std::string, int>> people();    // name, samples

    // Best match over all samples. Returns false when the store is empty.
    bool best_match(const float *feat, std::string &name, float &similarity);

private:
    bool rewrite_file();

    std::mutex m_mu;
    std::string m_path;
    int m_feat_len = 0;
    int m_max = 0;
    int m_count = 0;
    char (*m_names)[NAME_LEN] = nullptr;
    float *m_feats = nullptr; // m_max * m_feat_len floats, PSRAM
};
