#pragma once
#include "face_engine.hpp"
#include "face_store.hpp"
#include <atomic>

// Shared objects (defined in app_main.cpp)
extern FaceEngine *g_engine;
extern FaceStore g_store;
extern std::atomic<float> g_thr; // cosine similarity threshold

// Queue "enroll from the live camera" for the recognition task.
bool app_request_enroll(const char *name, int samples);
