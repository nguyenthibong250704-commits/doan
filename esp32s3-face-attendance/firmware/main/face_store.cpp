#include "face_store.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>

static const char *TAG = "face_store";
static constexpr uint32_t MAGIC = 0x46444231; // 'FDB1'

struct FileHeader {
    uint32_t magic;
    uint16_t feat_len;
    uint16_t reserved;
};

FaceStore::~FaceStore()
{
    heap_caps_free(m_names);
    heap_caps_free(m_feats);
}

std::string FaceStore::sanitize(const std::string &in)
{
    std::string o;
    for (unsigned char c : in) {
        if (c == ' ') {
            o += '_';
        } else if (c < 0x20 || c == 0x7f || c == ',' || c == '"' || c == '\\' || c == '<' || c == '>' || c == '&' ||
                   c == '\'' || c == '%' || c == '/') {
            continue;
        } else {
            o += (char)c;
        }
    }
    if (o.size() > (size_t)NAME_LEN - 1) {
        size_t cut = NAME_LEN - 1;
        while (cut > 0 && ((unsigned char)o[cut] & 0xC0) == 0x80) {
            cut--; // do not cut a UTF-8 character in half
        }
        o.resize(cut);
    }
    return o;
}

bool FaceStore::init(const char *path, int feat_len, int max_feats)
{
    std::lock_guard<std::mutex> lk(m_mu);
    m_path = path;
    m_feat_len = feat_len;
    m_max = max_feats;
    m_names = (char(*)[NAME_LEN])heap_caps_calloc(max_feats, NAME_LEN, MALLOC_CAP_SPIRAM);
    m_feats = (float *)heap_caps_malloc((size_t)max_feats * feat_len * sizeof(float), MALLOC_CAP_SPIRAM);
    if (!m_names || !m_feats) {
        ESP_LOGE(TAG, "not enough PSRAM for %d samples", max_feats);
        return false;
    }

    FILE *f = fopen(path, "rb");
    if (!f) {
        FILE *nf = fopen(path, "wb");
        if (!nf) {
            ESP_LOGE(TAG, "cannot create %s", path);
            return false;
        }
        FileHeader h = {MAGIC, (uint16_t)feat_len, 0};
        fwrite(&h, sizeof(h), 1, nf);
        fclose(nf);
        ESP_LOGI(TAG, "created empty database");
        return true;
    }
    FileHeader h;
    if (fread(&h, sizeof(h), 1, f) != 1 || h.magic != MAGIC || h.feat_len != feat_len) {
        ESP_LOGE(TAG, "database header mismatch; delete it with the 'clear' command");
        fclose(f);
        return false;
    }
    while (m_count < m_max) {
        if (fread(m_names[m_count], NAME_LEN, 1, f) != 1) {
            break;
        }
        if (fread(m_feats + (size_t)m_count * feat_len, sizeof(float), feat_len, f) != (size_t)feat_len) {
            break; // truncated record, ignore
        }
        m_count++;
    }
    fclose(f);
    ESP_LOGI(TAG, "loaded %d samples", m_count);
    return true;
}

bool FaceStore::add(const std::string &name, const float *feat)
{
    std::lock_guard<std::mutex> lk(m_mu);
    if (m_count >= m_max) {
        ESP_LOGE(TAG, "database full (%d samples)", m_max);
        return false;
    }
    char rec_name[NAME_LEN] = {};
    strncpy(rec_name, name.c_str(), NAME_LEN - 1);

    FILE *f = fopen(m_path.c_str(), "ab");
    if (!f) {
        ESP_LOGE(TAG, "cannot open %s", m_path.c_str());
        return false;
    }
    bool ok = fwrite(rec_name, NAME_LEN, 1, f) == 1 && fwrite(feat, sizeof(float), m_feat_len, f) == (size_t)m_feat_len;
    fclose(f);
    if (!ok) {
        ESP_LOGE(TAG, "write failed");
        return false;
    }
    memcpy(m_names[m_count], rec_name, NAME_LEN);
    memcpy(m_feats + (size_t)m_count * m_feat_len, feat, sizeof(float) * m_feat_len);
    m_count++;
    return true;
}

bool FaceStore::rewrite_file()
{
    FILE *f = fopen(m_path.c_str(), "wb");
    if (!f) {
        return false;
    }
    FileHeader h = {MAGIC, (uint16_t)m_feat_len, 0};
    bool ok = fwrite(&h, sizeof(h), 1, f) == 1;
    for (int i = 0; ok && i < m_count; i++) {
        ok = fwrite(m_names[i], NAME_LEN, 1, f) == 1 &&
            fwrite(m_feats + (size_t)i * m_feat_len, sizeof(float), m_feat_len, f) == (size_t)m_feat_len;
    }
    fclose(f);
    return ok;
}

int FaceStore::remove_person(const std::string &name)
{
    std::lock_guard<std::mutex> lk(m_mu);
    int w = 0, removed = 0;
    for (int r = 0; r < m_count; r++) {
        if (name == m_names[r]) {
            removed++;
            continue;
        }
        if (w != r) {
            memcpy(m_names[w], m_names[r], NAME_LEN);
            memcpy(m_feats + (size_t)w * m_feat_len, m_feats + (size_t)r * m_feat_len, sizeof(float) * m_feat_len);
        }
        w++;
    }
    m_count = w;
    if (removed > 0 && !rewrite_file()) {
        ESP_LOGE(TAG, "failed to rewrite database file");
    }
    return removed;
}

void FaceStore::clear()
{
    std::lock_guard<std::mutex> lk(m_mu);
    m_count = 0;
    rewrite_file();
}

int FaceStore::count()
{
    std::lock_guard<std::mutex> lk(m_mu);
    return m_count;
}

std::vector<std::pair<std::string, int>> FaceStore::people()
{
    std::lock_guard<std::mutex> lk(m_mu);
    std::map<std::string, int> m;
    for (int i = 0; i < m_count; i++) {
        m[m_names[i]]++;
    }
    return {m.begin(), m.end()};
}

bool FaceStore::best_match(const float *feat, std::string &name, float &similarity)
{
    std::lock_guard<std::mutex> lk(m_mu);
    if (m_count == 0) {
        return false;
    }
    int best = -1;
    float best_sim = -2.f;
    for (int i = 0; i < m_count; i++) {
        const float *e = m_feats + (size_t)i * m_feat_len;
        float s = 0.f;
        for (int k = 0; k < m_feat_len; k++) {
            s += e[k] * feat[k];
        }
        if (s > best_sim) {
            best_sim = s;
            best = i;
        }
    }
    name = m_names[best];
    similarity = best_sim;
    return true;
}
