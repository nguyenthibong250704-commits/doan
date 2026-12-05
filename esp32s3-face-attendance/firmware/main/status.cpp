#include "status.hpp"
#include "esp_timer.h"
#include <cstdio>
#include <deque>
#include <mutex>

namespace {
struct Event {
    std::string name;
    int sim_pct;
    int t_s;
};
std::mutex g_mu;
LiveStatus g_st;
std::deque<Event> g_events;
constexpr size_t MAX_EVENTS = 15;

// Names are sanitised on input (no quotes/backslashes); this is a safety net.
std::string esc(const std::string &s)
{
    std::string o;
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') {
            o += '\\';
            o += (char)c;
        } else if (c >= 0x20) {
            o += (char)c;
        }
    }
    return o;
}
} // namespace

void status_update(const LiveStatus &s)
{
    std::lock_guard<std::mutex> lk(g_mu);
    g_st = s;
}

void status_get(LiveStatus &out)
{
    std::lock_guard<std::mutex> lk(g_mu);
    out = g_st;
}

void status_event(const std::string &name, float sim)
{
    std::lock_guard<std::mutex> lk(g_mu);
    g_events.push_front({name, (int)(sim * 100.f), (int)(esp_timer_get_time() / 1000000)});
    if (g_events.size() > MAX_EVENTS) {
        g_events.pop_back();
    }
}

std::string status_json(int people, int samples)
{
    std::lock_guard<std::mutex> lk(g_mu);
    char buf[768];
    snprintf(buf, sizeof(buf),
             "{\"w\":%d,\"h\":%d,\"face\":%s,\"box\":[%d,%d,%d,%d],\"det\":%.2f,\"matched\":%s,"
             "\"name\":\"%s\",\"sim\":%.2f,\"thr\":%.2f,\"fps\":%.1f,\"people\":%d,\"samples\":%d,"
             "\"enroll\":{\"active\":%s,\"name\":\"%s\",\"done\":%d,\"total\":%d},\"up\":%d,\"events\":[",
             g_st.w, g_st.h, g_st.face ? "true" : "false", g_st.box[0], g_st.box[1], g_st.box[2], g_st.box[3],
             g_st.det, g_st.matched ? "true" : "false", esc(g_st.name).c_str(), g_st.sim, g_st.thr, g_st.ai_fps,
             people, samples, g_st.enroll_active ? "true" : "false", esc(g_st.enroll_name).c_str(), g_st.enroll_done,
             g_st.enroll_total, (int)(esp_timer_get_time() / 1000000));
    std::string out = buf;
    bool first = true;
    for (auto &e : g_events) {
        char eb[128];
        snprintf(eb, sizeof(eb), "%s{\"n\":\"%s\",\"s\":%d,\"t\":%d}", first ? "" : ",", esc(e.name).c_str(), e.sim_pct,
                 e.t_s);
        out += eb;
        first = false;
    }
    out += "]}";
    return out;
}
