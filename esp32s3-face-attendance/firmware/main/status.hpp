#pragma once
#include <cstdint>
#include <string>

// Live state shown on the web page (written by the recognition task).
struct LiveStatus {
    int w = 0, h = 0;
    bool face = false;
    int box[4] = {0, 0, 0, 0};
    float det = 0;
    bool matched = false;
    char name[32] = {};   // best candidate (may be below threshold)
    float sim = 0;
    float thr = 0;
    float ai_fps = 0;
    bool enroll_active = false;
    char enroll_name[32] = {};
    int enroll_done = 0, enroll_total = 0;
};

void status_update(const LiveStatus &s);
void status_get(LiveStatus &out);   // snapshot for the TFT
void status_event(const std::string &name, float sim); // a confirmed attendance event
std::string status_json(int people, int samples);
