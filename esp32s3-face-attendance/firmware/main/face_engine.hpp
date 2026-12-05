#pragma once
#include "dl_image_define.hpp"
#include "human_face_detect.hpp"
#include "human_face_recognition.hpp"
#include <mutex>
#include <vector>

struct FaceObservation {
    int num_faces = 0;           // faces found in the image
    float det_score = 0;         // detector confidence of the chosen (largest) face
    int box[4] = {0, 0, 0, 0};   // x1, y1, x2, y2
    std::vector<float> feat;     // L2-normalised embedding (feat_len floats)
};

// Detector + embedding network. The detector is the only part that needs to
// return 5 facial landmarks (the embedding net aligns the face with them), so
// replacing it later (e.g. with your own YOLO-pose model) only touches this file.
// observe() is thread-safe: the recognition task and web uploads share it.
class FaceEngine {
public:
    FaceEngine();
    int feat_len() { return m_feat.get_feat_len(); }
    // Detects faces, takes the largest one, returns its embedding.
    // Returns false when no usable face (or no landmarks) is found.
    bool observe(const dl::image::img_t &img, FaceObservation &out);

private:
    std::mutex m_mu;
    HumanFaceDetect m_detect;
    HumanFaceFeat m_feat;
};
