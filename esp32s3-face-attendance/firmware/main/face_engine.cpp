#include "face_engine.hpp"
#include "esp_log.h"
#include <algorithm>
#include <cstring>

static const char *TAG = "face_engine";

FaceEngine::FaceEngine() :
    m_detect(HumanFaceDetect::MSRMNP_S8_V1, /*lazy_load=*/false),
    m_feat(HumanFaceFeat::MFN_S8_V1, /*lazy_load=*/false)
{
    ESP_LOGI(TAG, "models loaded, embedding length = %d", m_feat.get_feat_len());
}

bool FaceEngine::observe(const dl::image::img_t &img, FaceObservation &out)
{
    std::lock_guard<std::mutex> lk(m_mu);
    std::list<dl::detect::result_t> &faces = m_detect.run(img);
    out.num_faces = (int)faces.size();
    if (faces.empty()) {
        return false;
    }
    // Largest face = the person standing in front of the camera.
    auto best = std::max_element(faces.begin(), faces.end(), [](const auto &a, const auto &b) {
        return a.box_area() < b.box_area();
    });
    if (best->keypoint.size() != 10) { // 5 landmarks x (x, y) are required for alignment
        ESP_LOGW(TAG, "detector returned %d keypoint values, expected 10", (int)best->keypoint.size());
        return false;
    }

    auto *t = m_feat.run(img, best->keypoint);
    const int n = m_feat.get_feat_len();
    if (!t || !t->data || t->size != n) {
        ESP_LOGW(TAG, "unexpected feature tensor");
        return false;
    }
    out.det_score = best->score;
    for (int i = 0; i < 4; i++) {
        out.box[i] = best->box[i];
    }
    out.feat.assign((const float *)t->data, (const float *)t->data + n); // copy: tensor is reused
    return true;
}
