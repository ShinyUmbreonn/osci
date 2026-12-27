// Vital, without its window: loads the installed CLAP plug-in and turns its options.
//
// Three threads meet here. "Main" is the host's interface thread: loading, saving and everything
// Vital wants to hear from there. "Audio" only calls process(). "Panel" is the editor's drawing thread,
// which turns options and leaves the rest to main through post().
#pragma once
#include <atomic>
#include <clap/clap.h>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

struct Option {
    clap_id id = 0;
    std::string shown, saved;              // Vital's names for it: on screen, and in a saved sound
    float def = 0;
    std::vector<std::string> choices;      // if it is a list
    bool centred = false;                  // zero is in the middle
    bool target = false;                   // can be modulated
};

// What a sound has besides options.
struct Sound {
    std::string name, table[3], shape[8], sample, macro[4];
    struct Wire { std::string source, target; } wire[64];
    // Lines are drawn through points, each stretch bent by its power. 0..1, upwards.
    struct Line { std::vector<float> x, y, power; bool smooth = false; } line[8], map[64];
    std::vector<float> peaks;              // of the sample: lowest and highest by turns
    std::string tables;                    // the wavetables as Vital writes them
};

class Engine {
public:
    static constexpr int Wires = 64;
    ~Engine();
    bool open(std::string& error);         // main
    const std::vector<Option>& options() const { return options_; }
    int find(const std::string& shown) const;   // -1: there is none
    int findSaved(const std::string& saved) const;

    float value(int i) const { return values_[size_t(i)].load(std::memory_order_relaxed); }
    std::string text(int i);               // its value in words
    void turn(int i, float v);             // panel
    void post(std::function<void()> job, bool quiet = false);  // panel: do this on main. quiet: the sound stays the same
    const std::string& plain() const { return plain_; }
    Sound sound();
    int words() const { return words_; }        // goes up whenever text() changed
    int version() const { return version_; }    // goes up whenever a whole sound was loaded

    bool bare = false;                     // nobody asks for texts and such after loading

    // Main.
    void tick();                           // now and then
    std::string save();                    // the sound, as Vital writes it
    bool load(const std::string& sound, std::string& error);
    bool loadPreset(const std::string& path, std::string& error);
    bool savePreset(std::string& name, std::string& error);  // under a name that's still free, next to Vital's own
    void init();                           // the plain sound Vital starts with
    bool loadTable(int osc, const std::string& path, std::string& error);
    bool loadShape(int lfo, const std::string& path, std::string& error);
    bool drawShape(int lfo, const Sound::Line& line, std::string& error);
    bool loadSample(const std::string& path, std::string& error);
    bool connect(int wire, const std::string& source, const std::string& target, std::string& error);  // empty: disconnect
    std::string say(int i, double v);      // what a value would read
    void activate(double rate, uint32_t block);
    void deactivate();
    uint32_t latency();
    std::function<void(int, float)> turned;     // an option was turned on the panel
    std::function<void()> loaded;               // a whole sound came in through the panel

    // Audio.
    struct In { std::vector<clap_event_note> notes; std::vector<clap_event_midi> midi; std::vector<clap_event_param_value> values; void clear() { notes.clear(); midi.clear(); values.clear(); } };
    static clap_event_note note(uint32_t at, bool on, int id, int channel, int key, double velocity);
    static clap_event_midi midi(uint32_t at, int a, int b, int c);
    void change(In&, uint32_t at, int i, double v);  // the host turned an option
    bool process(float* left, float* right, uint32_t frames, In& in, const clap_event_transport* when);  // false: silence

private:
    const clap_plugin* p_ = nullptr;
    const clap_plugin_params* params_ = nullptr;
    const clap_plugin_state* state_ = nullptr;
    const clap_plugin_timer_support* timers_ = nullptr;
    clap_host host_{};
    std::vector<Option> options_;
    std::map<std::string, int> byShown_, bySaved_;
    std::vector<std::atomic<float>> values_;
    std::vector<std::atomic<bool>> stale_;      // the words for it are out of date
    std::vector<std::atomic<double>> touched_;  // when the panel last turned it
    std::atomic<bool> anyStale_{false}, wantsMain_{false};
    std::atomic<int> version_{0}, words_{0};

    std::mutex busy_;                      // whoever talks to Vital holds it; the audio thread only tries
    std::atomic<double> heard_{-1};        // when process() last ran
    bool active_ = false, running_ = false;
    std::vector<std::pair<int, float>> toVital_;    // guarded by busy_

    std::mutex lock_;                      // the rest; never held for long, never taken by audio
    std::vector<std::string> texts_;
    std::vector<std::pair<int, float>> turned_;
    std::vector<std::pair<std::function<void()>, bool>> jobs_;
    Sound sound_;
    std::string plain_;

    struct Timer { clap_id id; uint32_t ms; double due; };
    std::vector<Timer> clocks_;
    clap_id nextTimer_ = 1;
    void flush();                          // with busy_
    void refresh();                        // reads everything back
    std::string saveNow();
    bool loadNow(const std::string&);
    static const void* extension(const clap_host*, const char*);
};

std::string base64(const std::vector<int16_t>& samples);
std::filesystem::path vitalDir();          // where Vital keeps presets and such
// Paths and names are UTF-8 on every system.
inline std::string utf8(const std::filesystem::path& p) { const std::u8string s = p.u8string(); return {s.begin(), s.end()}; }
inline std::filesystem::path pathOf(const std::string& s) { return std::u8string(s.begin(), s.end()); }
