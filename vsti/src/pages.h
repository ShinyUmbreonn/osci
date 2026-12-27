// Every instrument's options as pages of osci's panel. Lives on the editor's drawing thread.
#pragma once
#include "builtin.h"
#include "engine.h"
#include "graphs.h"
#include "panel.h"
#include <array>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

class Pages {
public:
    // osci's own pages come first: the scope, its looks, its text. Then those of the instruments.
    static constexpr int First = 3, OrganPage = 18, DrumPage = 24, End = 25;
    Pages(Engine& e, Builtin& b, Panel& p, std::shared_ptr<Probe> probe) : e_(e), own_(b), p_(p), probe_(std::move(probe)), meter_(*probe_) {}
    void build();
    int first() const;                     // of the instrument that plays; 0: it has none
    void sync();                           // every frame: knobs follow Vital, Vital follows the knobs
    void draw(int left, int winH, const CrtSettings& look, double dt);  // the graphs, over the panel
    void chooser(int page);                // the line that leads to all other pages
    std::string message();                 // something to tell, once
    std::vector<std::string> missing() const;  // options that no page shows
    static const std::vector<std::string>& names();
    bool within(int page) const;           // one of the instrument that plays

private:
    using Opt = std::function<int()>;      // which option it is may change with the tab
    // One control.
    struct Bind {
        Opt option;
        int was = -2;
        float f = 0, seen = -1;            // f: what a knob points at
        int i = 0;
        bool b = false;
        enum { Knob, List, Switch } kind = Knob;
        int count = 2;
    };
    Engine& e_;
    Builtin& own_;
    // The options of both: the built-in ones count from here.
    static constexpr int Own = 100000;
    float value(int i) const { return i >= Own ? own_.value(i - Own) : e_.value(i); }
    void turn(int i, float v) { i >= Own ? own_.turn(i - Own, v) : e_.turn(i, v); }
    float usual(int i) const { return i >= Own ? own_.controls()[size_t(i - Own)].def : e_.options()[size_t(i)].def; }
    std::string text(int i) { return i >= Own ? own_.controls()[size_t(i - Own)].say(own_.value(i - Own)) : e_.text(i); }
    std::string say(int i, float x) { return i >= Own ? own_.controls()[size_t(i - Own)].say(x) : e_.say(i, double(x)); }
    bool centred(int i) const { return i >= 0 && (i >= Own ? own_.controls()[size_t(i - Own)].centred : e_.options()[size_t(i)].centred); }
    bool vital_ = false;                   // it's installed
    void organ();
    void division(int which, const char* title);
    void drum();
    void pull(const std::vector<const char*>& keys);  // these stops and no others
    Panel& p_;
    std::shared_ptr<Probe> probe_;
    std::shared_ptr<bool> here_ = std::make_shared<bool>(true);  // jobs left behind on main check it
    std::deque<Bind> binds_;               // the panel keeps pointers into it
    std::vector<bool> shown_;
    int version_ = -1, words_ = -1;
    Sound sound_;
    std::string error_, said_;
    std::mutex lock_;                      // main leaves messages in said_

    // Notes to snap to: twelve bits and one for all octaves.
    struct Snap { Opt option; int was = -2; float seen = -1; bool note[13]{}, had[13]{}; };
    std::deque<Snap> snaps_;

    // Pages with tabs show one of several: "#" in the name of an option stands for the chosen one.
    int osc_ = 0, filter_ = 0, env_ = 0, lfo_ = 0, random_ = 0, band_ = 0;
    int* tab_ = nullptr;
    std::vector<std::string> tabs_;
    void tabs(int* which, std::vector<std::string> options, std::vector<std::string> labels = {});
    void whole() { tab_ = nullptr; }

    int wire_ = 0;                         // of the modulation page
    std::string source_, group_, target_;
    int wireWas_ = -1;
    void rewire();

    int effect_ = 0;                       // of the order of effects
    void move(int by);
    std::vector<int> order() const;

    // Graphs.
    Tubes tubes_;
    Meter meter_;
    std::atomic<int> tables_{0};           // goes up when the probe has new wavetables
    std::string tablesAre_;
    bool asked_ = false;
    float clock_ = 0;                      // seconds, for what moves by itself
    Sound::Line edit_;                     // the LFO being drawn
    int editIs_ = -1, editVersion_ = -1;
    bool edited_ = false, round_ = false, roundWas_ = false;
    float zoom_ = 1;                       // of the envelope
    std::vector<float> waveOf_, wave_, room_, hitOf_, hit_;   // of the organ, its room, the drum
    std::array<float, 2> roomOf_{};
    struct Pull { Opt x, y, z; std::function<Graph::Dot()> at; std::function<std::pair<float, float>()> per; std::function<bool()> when; };
    Graph& graph(float h, std::vector<Pull> pulls = {}, const std::string& lit = "");
    Pull at(const std::string& x, float x0, float x1, const std::string& y, float y0, float y1, const std::string& z = "");
    float v(const Opt& o) const { const int i = o(); return i < 0 ? 0 : value(i); }
    void add(const Opt& o, float d);
    std::vector<float> ask(const std::string& kind, const std::vector<std::string>& depends, size_t also, std::function<std::vector<float>(Probe&, const Probe::Values&)> how);
    std::map<std::string, std::vector<int>> groups_;
    std::map<std::string, size_t> last_;
    std::vector<float> response(const std::string& of, float middle, float perDb);
    void oscGraph(float h);
    void filterGraph(float h, bool tabbed);
    void envelopeGraph(float h);
    void lfoGraph(float h);
    void randomGraph(float h);
    void wireGraph(float h, const Opt& amount, const Opt& power, const Opt& both);
    void compressorGraph(float h);
    void reverbGraph(float h);

    std::string cased(const std::string&) const;  // Vital's words in osci's letters
    int need(const std::string& name);
    Opt opt(const std::string& name);
    void knob(const char* label, const std::string& option);
    void knob(const char* label, Opt option, bool centred, bool small = false);
    void value(const char* label, const std::string& option);  // a knob without a dial: the graph above turns it
    void list(const char* label, const std::string& option);
    void flip(const char* label, const std::string& option);
    void flip(const char* label, Opt option);
    void snap(const std::string& option);
    void begin(const char* title);
    int page_ = First;
    void head(const char* title) { p_.section(title); }
    void row() { p_.endRow(); }
    void files(const char* label, const char* folder, const char* ending, std::function<std::string()> current, std::function<bool(const std::string&, std::string&)> load);
    void does(std::function<bool(std::string&)> job);
    void filter(const std::string& n);
    void wires();
};
