// Stands in for Vital where there is none: the same options and sounds, but it only hums.
#include "../src/names.h"
#include <clap/clap.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>
using Json = nlohmann::json;

static constexpr uint32_t Count = std::size(kNames);
struct Fake {
    clap_plugin plugin{};
    double v[Count];
    Json rest;             // of the sound
    double rate = 48000, at = 0;
    int key = -1;
    void take(const clap_input_events* in) {
        for (uint32_t i = 0, n = in->size(in); i < n; i++) {
            const clap_event_header* h = in->get(in, i);
            if (h->type == CLAP_EVENT_PARAM_VALUE) {
                auto* e = reinterpret_cast<const clap_event_param_value*>(h);
                if (e->param_id < Count) v[e->param_id] = e->value;
            } else if (h->type == CLAP_EVENT_NOTE_ON) key = reinterpret_cast<const clap_event_note*>(h)->key;
            else if (h->type == CLAP_EVENT_NOTE_OFF) key = -1;
        }
    }
};
static Fake& me(const clap_plugin* p) { return *static_cast<Fake*>(p->plugin_data); }

static const clap_plugin_params params = {
    [](const clap_plugin*) { return Count; },
    [](const clap_plugin*, uint32_t i, clap_param_info* o) {
        if (i >= Count) return false;
        *o = {};
        o->id = i;
        snprintf(o->name, sizeof o->name, "%s", kNames[i].shown);
        o->max_value = 1;
        o->default_value = 0;
        return true;
    },
    [](const clap_plugin* p, clap_id i, double* o) { return i < Count && (*o = me(p).v[i], true); },
    [](const clap_plugin*, clap_id, double v, char* o, uint32_t n) { snprintf(o, n, "%.4g%%", v * 100); return true; },
    [](const clap_plugin*, clap_id, const char* s, double* o) { *o = atof(s) / 100; return true; },
    [](const clap_plugin* p, const clap_input_events* in, const clap_output_events*) { me(p).take(in); }};

static const clap_plugin_state state = {
    [](const clap_plugin* p, const clap_ostream* o) {
        Json j = me(p).rest;
        for (uint32_t i = 0; i < Count; i++) j["settings"][kNames[i].saved] = me(p).v[i];
        const std::string s = j.dump();
        for (size_t at = 0; at < s.size();) {
            const int64_t n = o->write(o, s.data() + at, s.size() - at);
            if (n <= 0) return false;
            at += size_t(n);
        }
        return true;
    },
    [](const clap_plugin* p, const clap_istream* in) {
        std::string s;
        char b[4096];
        for (int64_t n; (n = in->read(in, b, sizeof b)) > 0;) s.append(b, size_t(n));
        Json j = Json::parse(s, nullptr, false);
        if (!j.is_object() || !j["settings"].is_object()) return false;
        for (uint32_t i = 0; i < Count; i++) if (auto it = j["settings"].find(kNames[i].saved); it != j["settings"].end() && it->is_number()) me(p).v[i] = *it;
        me(p).rest = std::move(j);
        return true;
    }};

static const clap_plugin_descriptor kind = {CLAP_VERSION, "fake", "Vital", "", "", "", "", "0", "", nullptr};
static const clap_plugin* create(const clap_plugin_factory*, const clap_host*, const char*) {
    auto* f = new Fake;
    std::fill_n(f->v, Count, 0.);
    f->rest = {{"synth_version", "1.6.4"}, {"preset_name", ""}, {"settings", {{"lfos", Json::array()}, {"wavetables", Json::array()}, {"modulations", Json::array()}, {"sample", {{"name", ""}, {"length", 1}, {"sample_rate", 48000}, {"samples", "AAA="}}}}}};
    for (int i = 0; i < 8; i++) f->rest["settings"]["lfos"].push_back({{"name", "Triangle"}, {"num_points", 3}, {"points", {0, 1, .5, 0, 1, 1}}, {"powers", {0, 0, 0}}, {"smooth", false}});
    f->plugin = {&kind, f,
        [](const clap_plugin*) { return true; },
        [](const clap_plugin* p) { delete &me(p); },
        [](const clap_plugin* p, double rate, uint32_t, uint32_t) { me(p).rate = rate; return true; },
        [](const clap_plugin*) {}, [](const clap_plugin*) { return true; }, [](const clap_plugin*) {}, [](const clap_plugin*) {},
        [](const clap_plugin* p, const clap_process* d) -> clap_process_status {
            Fake& f = me(p);
            f.take(d->in_events);
            for (uint32_t i = 0; i < d->frames_count; i++) {
                f.at += 440 * std::pow(2, (f.key - 69) / 12.) / f.rate;
                f.at -= std::floor(f.at);
                for (int c = 0; c < 2; c++) d->audio_outputs[0].data32[c][i] = f.key < 0 ? 0 : float(.2 * std::sin(6.283185307 * f.at));
            }
            return CLAP_PROCESS_CONTINUE;
        },
        [](const clap_plugin*, const char* id) -> const void* { return !strcmp(id, CLAP_EXT_PARAMS) ? static_cast<const void*>(&params) : !strcmp(id, CLAP_EXT_STATE) ? &state : nullptr; },
        [](const clap_plugin*) {}};
    return &f->plugin;
}

static const clap_plugin_factory factory = {[](const clap_plugin_factory*) { return 1u; }, [](const clap_plugin_factory*, uint32_t) { return &kind; }, create};
extern "C" CLAP_EXPORT const clap_plugin_entry clap_entry;
extern "C" CLAP_EXPORT const clap_plugin_entry clap_entry = {CLAP_VERSION, [](const char*) { return true; }, [] {},
    [](const char* id) -> const void* { return !strcmp(id, CLAP_PLUGIN_FACTORY_ID) ? &factory : nullptr; }};
