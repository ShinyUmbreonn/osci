// osci - live XY oscilloscope
#include "render.h"
#include "strip.h"
#include "tracer.h"
#include "web.h"
#include "audio.h"
#include "player.h"
#include "scope.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <sstream>

namespace fs = std::filesystem;

static void usage() {
    puts("osci - live XY oscilloscope\n\n"
         "  osci [options] [audio files]\n"
         "    --source monitor|mic|test   input (default: what's playing)\n"
         "    --start SECONDS             where to begin in the first file\n"
         "    --target NAME               capture (or play files to) one PipeWire node (elsewhere: part of a device name)\n"
         "    --pattern N                 test pattern 1-8 (implies --source test); 8 is the 3D model given\n"
         "    --sound                     play the test pattern through the speakers too\n"
         "    --set NAME=VALUE            override a setting, names as in the settings file\n"
         "    --text \"SONG NAME\"         put text behind the trace\n"
         "    --fresh                     ignore saved settings, and leave them alone\n"
         "    --5103n                     look of a Tektronix 5103N\n"
         "    --fullscreen\n"
         "    --shot FILE.png             render offscreen for --seconds N (default 1), save, exit\n"
         "    --render                    turn the given files into videos in Videos/osci without playing them, exit\n"
         "    --copies N                  of the picture or model a song draws, up to 48\n"
         "    --web pc|wifi               show the tube in a web browser, on this PC or on others in your home network, too\n"
         "    --size WxH                  window or shot size\n"
         "    --fps N                     frame rate used by --shot (default 120)\n\n"
         "  Tab panel   F fullscreen   Space hold   P photo   R record video   W wave / XY   V 3D (experimental)   E erase   K keep (storage screen)   G phosphor   T tube\n"
         "  S source    1-5 test patterns   7 pong   8 3D model   D draw on the screen   Z undo stroke   J show lines joining strokes   M hear test pattern   6 Tek 5103N look   A fit   X/Y invert   arrows gain, intensity (Shift: brightness)   0 reset   Ctrl+Q quit\n"
         "  O open files   [ ] seek 5 s   N / B next, previous file   buttons, seek bar and volume are under the tube\n"
         "  Second page: a song can draw a picture you trace, or a 3D model (GLB, OBJ, STL), and a model can be a sound of its own. Either can be dropped on the window or named like a song.\n"
         "  Plays FLAC, WAV, AIFF, OGG, Opus and MP3; files can also be dropped on the window.");
}

int main(int argc, char** argv) {
    Scope scope;  // outlives the player, whose thread may be using its generator
    Settings& st = scope.st;
    Panel& panel = scope.panel;
    bool& hold = scope.hold;
    std::string target, shot, setErr, caption;
    bool hasCaption = false, renderOnly = false;
    std::vector<std::string> script;
    std::string windowShot;
    int copies = 1, webAt = 0;
    size_t scriptAt = 0;
    double scriptDue = 0;
    std::vector<std::string> sets;
    std::vector<std::string> files;
    double startAt = 0;
    double shotSeconds = 1, shotFps = 120;
    int winW = 1240, winH = 780, source = -1, pattern = -1;
    bool fresh = false, full = false, tek = false, sound = false;  // sound: test signal on the speakers, never saved
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) { fprintf(stderr, "osci: %s needs a value\n", a.c_str()); exit(2); }
            return argv[++i];
        };
        if (a == "--source") {
            std::string v = next();
            source = v == "monitor" ? 0 : v == "mic" ? 1 : v == "test" ? 2 : -1;
            if (source < 0) { fprintf(stderr, "osci: unknown source '%s'\n", v.c_str()); return 2; }
        }
        else if (a == "--target") target = next();
        else if (a == "--pattern") { pattern = atoi(next().c_str()) - 1; source = 2; }
        else if (a == "--sound") sound = true;
        else if (a == "--set") sets.push_back(next());
        else if (a == "--start") startAt = atof(next().c_str());
        else if (a == "--text") caption = next(), hasCaption = true;
        else if (a == "--fresh") fresh = true;
        else if (a == "--5103n") tek = true;
        else if (a == "--fullscreen") full = true;
        else if (a == "--shot") shot = next();
        else if (a == "--render") renderOnly = true;
        else if (a == "--copies") copies = atoi(next().c_str());
        else if (a == "--web") {
            const std::string v = next();
            webAt = v == "pc" ? Web::Here : v == "wifi" ? Web::Home : -1;
            if (webAt < 0) { fprintf(stderr, "osci: --web wants pc or wifi\n"); return 2; }
        }
        else if (a == "--script") {  // for tests: "wait 1; click 970 618; type hello; key Return; drag 1 2 3 4; shot a.png"
            std::istringstream s(next());
            for (std::string k; std::getline(s, k, ';');) if (size_t at = k.find_first_not_of(' '); at != std::string::npos) script.push_back(k.substr(at));
        }
        else if (a == "--seconds") shotSeconds = atof(next().c_str());
        else if (a == "--fps") shotFps = std::clamp(atof(next().c_str()), 10.0, 1000.0);
        else if (a == "--size") {
            if (sscanf(next().c_str(), "%dx%d", &winW, &winH) != 2 || winW < 200 || winH < 160 || winW > 8192 || winH > 8192) {
                fprintf(stderr, "osci: --size wants WxH\n");
                return 2;
            }
        } else if (!a.empty() && a[0] != '-') files.push_back(a);
        else { usage(); return a == "-h" || a == "--help" ? 0 : 2; }
    }
    ConfigSync sync;
    if (!fresh) {
        std::ifstream f(configFile());
        st.read(f);
        sync.adopt(st);
    }
    if (!fresh) scope.caption.sync();
    if (hasCaption) scope.caption.set(caption);
    if (tek) st.tek5103N();
    if (st.source == 3) st.source = 0;
    if (!files.empty()) st.source = 3;
    if (source >= 0) st.source = source;
    if (pattern >= 0) st.pattern = pattern;
    for (auto& kv : sets) {
        size_t eq = kv.find('=');
        bool hit = false;
        if (eq != std::string::npos)
            st.each([&](const char* n, auto& x) {
                if (kv.compare(0, eq, n) == 0 && strlen(n) == eq) {
                    x = static_cast<std::remove_reference_t<decltype(x)>>(atof(kv.c_str() + eq + 1));
                    hit = true;
                }
            });
        if (!hit) { fprintf(stderr, "osci: bad --set '%s'\n", kv.c_str()); return 2; }
    }
    st.clamp();

    SDL_SetAppMetadata("osci", "0.4.5", "osci");
    if (!shot.empty() || renderOnly) {
#ifdef __linux__
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
#endif
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "osci: %s\n", SDL_GetError()); return 1; }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);  // macOS insists
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_WindowFlags flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (full) flags |= SDL_WINDOW_FULLSCREEN;
    if (!shot.empty() || renderOnly) flags |= SDL_WINDOW_HIDDEN;
    SDL_Window* win = SDL_CreateWindow("osci", winW, winH, flags);
    SDL_GLContext gl = win ? SDL_GL_CreateContext(win) : nullptr;
    if (!gl) { fprintf(stderr, "osci: needs OpenGL 4.1: %s\n", SDL_GetError()); if (shot.empty()) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "osci", "osci needs a graphics driver with OpenGL 4.1.", win); return 1; }
    SDL_SetWindowMinimumSize(win, 420, 320);
    SDL_GL_SetSwapInterval(1);

    Audio audio;
    Player player;
    size_t track = 0;
    Link link;                            // to another osci that is playing
    bool linked = false;
    scope.init();

    bool running = true, soundWas = false;
    int openSource = -1;
    auto now = [] { return double(SDL_GetTicksNS()) * 1e-9; };
    auto playTrack = [&](size_t i) {  // skips files that won't open
        for (size_t tries = 0; tries < files.size(); tries++) {
            track = (i + tries) % files.size();
            player.title = fs::path(files[track]).stem().string();
            if (player.open(files[track], target)) {
                st.source = 3;
                hold = false;
                if (player.silent()) scope.say("no speakers found, playing silently");
                panel.invalidate();
                return true;
            }
            fprintf(stderr, "osci: %s: %s\n", files[track].c_str(), player.error().c_str());
            scope.say("can't play " + fs::path(files[track]).filename().string());
        }
        if (st.source == 3) st.source = 0;
        panel.invalidate();
        return false;
    };
    // --- a song that draws a picture or a model
    Tracer tracer;
    bool morphing = true;                 // the switch; it takes a picture or model, too
    std::vector<Edge> model;
    bool solid = true;
    std::string figure;                   // name of what is being drawn
    // The model by itself, as a sound.
    bool wired = false, wiredWas = false, pickToWire = false, soundBefore = false;
    int sourceBefore = 0, patternBefore = 0;
    std::string wireName;
    float morphK = .3f, spinK = .5f, tiltK = .5f, copyK = 0, pitchK = .5f;
    int see = 0;                          // how much of the picture being traced
    static constexpr int kGrids[][2] = {{1, 1}, {2, 1}, {2, 2}, {3, 2}, {3, 3}, {4, 3}, {5, 4}, {6, 5}, {8, 6}};
    auto grid = [&] { return kGrids[std::lround(copyK * float(std::size(kGrids) - 1))]; };
    while (copyK < 1 && grid()[0] * grid()[1] < copies) copyK = std::min(1.f, copyK + 1 / float(std::size(kGrids) - 1));
    const int* gridWas = kGrids[0];
    std::future<std::string> saving;
    auto usePath = [&] {
        auto p = !morphing ? nullptr : model.empty() ? std::make_shared<const Path>(tracer.lines(), gridWas[0], gridWas[1]) : std::make_shared<const Path>(model, gridWas[0], gridWas[1]);
        player.draw(p && p->size() ? p : nullptr);
    };
    auto extension = [](const std::string& f) {
        std::string e = f.substr(std::min(f.size(), f.find_last_of('.')));
        for (char& c : e) c = char(tolower(static_cast<unsigned char>(c)));
        return e;
    };
    // Sorts out what kind of file it is. Songs are left in the list.
    auto openFigures = [&](std::vector<std::string>& list) {
        std::erase_if(list, [&](const std::string& f) {
            const std::string e = extension(f);
            const bool shape = e == ".obj" || e == ".stl" || e == ".glb", photo = e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".bmp" || e == ".gif" || e == ".tga";
            if (!shape && !photo) return false;
            std::string error;
            if (shape) {
                auto edges = loadModel(f, error);
                if (!edges.empty()) {
                    model = std::move(edges);
                    figure = wireName = fs::path(f).stem().string();
                    scope.gen.setModel(model);
                    tracer.on = false;
                    if (spinK == .5f) spinK = .6f;
                    if (tiltK == .5f) tiltK = .6f;
                }
            } else if (tracer.load(f, error)) {
                model.clear();
                figure = tracer.name();
                spinK = tiltK = .5f;
                tracer.on = tracer.empty();
                if (tracer.on) st.panel = true, panel.show(1);
            }
            if (!error.empty()) fprintf(stderr, "osci: %s: %s\n", f.c_str(), error.c_str()), scope.say(error);
            else if (morphing = true; shape && pickToWire) wired = true;
            else if (!tracer.on && st.source != 3 && !(shape && scope.modelMode())) scope.say("now pick a song");
            usePath();
            panel.invalidate();
            return true;
        });
    };

    // --- films without playing
    Render render;
    bool rendering = false;               // the switch
    int dropping = 0;                     // what files dropped on the window are for: play, render
    bool pickToRender = false;            // the open picker's files are to be rendered
    auto film = [&](const std::vector<std::string>& songs) {
        if (songs.empty()) return;
        render.add(songs, st, scope.caption, player.morph);
        rendering = true;
        panel.invalidate();
    };

    // --- the tube in a web browser
    Web web;
    auto openWeb = [&] {
        if (webAt == Web::Off) webAt = Web::Here;
        std::string error;
        if (!web.open(Web::Reach(webAt), error)) webAt = Web::Off, scope.say(error);
        else if (!SDL_OpenURL(web.address().c_str())) scope.say("open " + web.address());
        panel.invalidate();
    };

    // The picker answers on another thread, so it hands the list over as an event.
    const Uint32 evFiles = SDL_RegisterEvents(1);
    auto openKind = [&](const SDL_DialogFileFilter* filters, int n) {
        SDL_ShowOpenFileDialog([](void* ev, const char* const* list, int) {
            if (!list || !*list) {
                if (!list) fprintf(stderr, "osci: file picker: %s\n", SDL_GetError());
                return;
            }
            auto* v = new std::vector<std::string>;
            for (; *list; list++) v->push_back(*list);
            SDL_Event e;
            SDL_zero(e);
            e.type = Uint32(reinterpret_cast<uintptr_t>(ev));
            e.user.data1 = v;
            if (!SDL_PushEvent(&e)) delete v;
        }, reinterpret_cast<void*>(uintptr_t(evFiles)), win, filters, n, nullptr, true);
    };
    auto openDialog = [&] {
        pickToRender = pickToWire = false;
        static const SDL_DialogFileFilter k[] = {{"Audio", "wav;flac;aiff;aif;ogg;opus;mp3;w64;caf;au"}, {"All files", "*"}};
        openKind(k, 2);
    };
    auto openPicture = [&] {
        static const SDL_DialogFileFilter k[] = {{"Pictures", "png;jpg;jpeg;bmp;gif;tga"}};
        openKind(k, 1);
    };
    auto openModel = [&] {
        pickToWire = false;
        static const SDL_DialogFileFilter k[] = {{"3D models", "glb;obj;stl"}};
        openKind(k, 1);
    };
    auto pickWire = [&] { openModel(); pickToWire = true; };
    auto play = [&](std::vector<std::string>& list, bool drop = false) {
        openFigures(list);
        pickToWire = false;
        if (drop ? dropping == 1 : pickToRender) film(list), list.clear();
        pickToRender = false;
        if (!list.empty()) files.swap(list), playTrack(0);
        list.clear();
    };
    auto saveSong = [&] {
        if (saving.valid()) return scope.say("still saving");
        if (files.empty() || !player.morph.active()) return scope.say(files.empty() ? "pick a song first" : "nothing to draw yet");
        const fs::path dir = homeDir() / "Music" / "osci";
        std::error_code ec;
        fs::create_directories(dir, ec);
        const std::string name = fs::path(files[track]).stem().string() + " draws " + figure;
        fs::path to;
        for (int i = 1; i == 1 || fs::exists(to, ec); i++) to = dir / (name + (i > 1 ? " " + std::to_string(i) : "") + ".flac");
        scope.say("saving");
        auto like = std::make_shared<Morph>();
        like->amount = player.morph.amount.load(); like->spin = player.morph.spin.load(); like->tilt = player.morph.tilt.load(); like->solid = solid;
        like->set(player.morph.path());
        saving = std::async(std::launch::async, [song = files[track], like, to] {
            std::string error;
            return saveMorph(song, *like, to.string(), error) ? "saved " + to.filename().string() : error;
        });
    };
    auto saveModel = [&] {
        if (saving.valid()) return scope.say("still saving");
        if (!scope.gen.hasModel()) return scope.say("pick a 3D model first");
        const fs::path dir = homeDir() / "Music" / "osci";
        std::error_code ec;
        fs::create_directories(dir, ec);
        fs::path to;
        for (int i = 1; i == 1 || fs::exists(to, ec); i++) to = dir / (wireName + (i > 1 ? " " + std::to_string(i) : "") + ".flac");
        scope.say("saving");
        auto like = std::make_shared<Wire>();
        scope.gen.likeModel(*like);
        saving = std::async(std::launch::async, [like, to] {
            std::string error;
            return saveWire(*like, to.string(), error) ? "saved " + to.filename().string() : error;
        });
    };
    auto toggleFull = [&] { SDL_SetWindowFullscreen(win, !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN)); };

    panel.keyboard = true;
    panel.section("INPUT", 1);
    panel.select("SOURCE", &st.source, {"PLAYING NOW", "MICROPHONE", "TEST SIGNAL", "FILE"});
    {
        std::vector<std::string> names(Generator::Names, Generator::Names + Generator::Count);
        panel.select("PATTERN", &st.pattern, names);
    }
    panel.toggle("PLAY PATTERN ON SPEAKERS", &sound);
    panel.endRow();
    auto pickRender = [&] { openDialog(); pickToRender = true; };
    scope.addControls(openDialog, [&] {
        panel.section("QUICK RENDER");
        panel.select("DROPPING A FILE", &dropping, {"PLAYS IT", "RENDERS IT"}, [&] {
            return render.active() ? render.progress() : std::string("videos go to Videos/osci");
        });
        panel.toggle("RENDER THIS SONG", &rendering);
        panel.button("PICK FILES", pickRender);
        panel.endRow();
        panel.section("A SONG THAT DRAWS");
        panel.button("SONG", openDialog);
        panel.button("PICTURE", openPicture);
        panel.button("3D MODEL", openModel);
        panel.endRow();
        panel.toggle("TRACE", &tracer.on);
        panel.toggle("ON", &morphing);
        panel.toggle("SOLID", &solid);
        panel.button("SAVE", saveSong);
        panel.endRow();
        panel.knob("MORPH", &morphK, .3f, [&] { return morphK <= 0 ? std::string("PICTURE") : morphK >= 1 ? std::string("SONG") : fmt("%.0f %%", morphK * 100); });
        panel.knob("SPIN", &spinK, .5f, [&] { return player.morph.spin == 0 ? std::string("STILL") : fmt("%+.2f/s", player.morph.spin); }, true);
        panel.knob("TILT", &tiltK, .5f, [&] { return fmt("%+.0f°", player.morph.tilt * 57.29578); }, true);
        panel.knob("COPIES", &copyK, 0, [&] { return grid()[0] * grid()[1] == 1 ? std::string("ONE") : std::to_string(grid()[0]) + " x " + std::to_string(grid()[1]); });
        panel.section("TRACING");
        panel.select("TOOL", &tracer.tool, {"LINES", "CURVES"}, [&] {
            return std::string(!tracer.loaded() ? "open a picture first" : tracer.drawing() ? "right click ends it" : "click to add points, drag to move them");
        });
        panel.select("PICTURE", &see, {"FAINT", "HALF", "CLEAR", "HIDDEN"});
        panel.button("UNDO", [&] { tracer.undo(); });
        panel.button("CLEAR", [&] { tracer.clear(); });
        panel.endRow();
        panel.section("JUST THE MODEL");
        panel.button("3D MODEL", pickWire);
        panel.toggle("PLAY", &wired);
        panel.toggle("SOLID", &solid);
        panel.button("SAVE", saveModel);
        panel.endRow();
        panel.knob("PITCH", &pitchK, .5f, [&] { return fmt("%.0f Hz", scope.gen.wire.hertz()); }, true);
        panel.knob("SPIN", &spinK, .5f, [&] { return player.morph.spin == 0 ? std::string("STILL") : fmt("%+.2f/s", player.morph.spin); }, true);
        panel.knob("TILT", &tiltK, .5f, [&] { return fmt("%+.0f°", player.morph.tilt * 57.29578); }, true);
        panel.endRow();
        panel.page(3);
        panel.section("WEB BROWSER", -1, 1);
        panel.select("SHOW IT ON", &webAt, {"OFF", "THIS PC", "HOME WIFI"}, [&] {
            const int n = web.watching();
            return web.address().empty() ? std::string("watch osci in a browser") : web.address() + (n ? "   " + std::to_string(n) + " watching" : "");
        });
        panel.button("OPEN", openWeb);
        panel.endRow();
    });
    bool morphWas = morphing, traceWas = false, drawWas = false;
    // Every frame, before the signal is made.
    auto figures = [&] {
        player.morph.amount = morphK;
        player.morph.solid = solid;
        const float s = (spinK - .5f) * 2;
        player.morph.spin = std::abs(s) < .03f ? 0 : s * std::abs(s);
        player.morph.tilt = std::abs(tiltK - .5f) < .01f ? 0 : (tiltK - .5f) * 3.1415927f;
        tracer.opacity = std::array{.4f, .7f, 1.f, 0.f}[size_t(see)];
        Wire& wire = scope.gen.wire;
        wire.pitch = pitchK; wire.spin = player.morph.spin.load(); wire.tilt = player.morph.tilt.load(); wire.solid = solid;
        // The switch stands for that pattern, played on the speakers.
        if (wired && !wiredWas && !scope.gen.hasModel()) wired = false, pickWire();
        const auto heard = [&] { return scope.modelMode() && sound; };
        if (wired && !wiredWas && !heard()) {
            sourceBefore = st.source; patternBefore = st.pattern; soundBefore = sound;
            st.source = 2; st.pattern = Generator::Model;
            sound = true;
            hold = false;
        } else if (!wired && wiredWas && heard()) {
            st.source = sourceBefore; st.pattern = patternBefore;
            sound = soundBefore;
        }
        wired = heard();
        if (wired != wiredWas) wiredWas = wired, panel.invalidate();
        if (tracer.on && !traceWas && !tracer.loaded()) tracer.on = false, openPicture();
        if (tracer.on && !traceWas && !model.empty()) model.clear(), figure = tracer.name(), spinK = tiltK = .5f, usePath();
        if (tracer.on && st.panel && panel.shown() != 1) tracer.on = false;  // the page was left
        if (!tracer.on) tracer.finish();
        if (tracer.on != traceWas || tracer.drawing() != drawWas) panel.invalidate();
        // While tracing the beam runs right under the traced lines.
        float want = 1;
        if (tracer.on && tracer.loaded() && player.morph.active() && st.source == 3) {
            want = scope.divs(tracer.unit()) / st.divPerFS() / Morph::Scale;
        }
        st.zoom = std::isfinite(want) ? std::clamp(want, .05f, 50.f) : 1;
        traceWas = tracer.on;
        drawWas = tracer.drawing();
        const int* g = tracer.on ? kGrids[0] : grid();  // traced one at a time
        if (tracer.changed() || morphing != morphWas || g != gridWas) gridWas = g, usePath();
        morphWas = morphing;
        if (saving.valid() && saving.wait_for(std::chrono::seconds(0)) == std::future_status::ready) scope.say(saving.get());
    };

    // On hold a picture or model stays, clean and at the angle it had. Made aside, as it takes a moment.
    using Still = std::pair<std::vector<Frame>, int>;
    std::future<Still> posing;
    struct Pose { const void* what = nullptr; float tilt = 0, pitch = 0; bool solid = false; bool operator==(const Pose&) const = default; } posed;
    bool stillWas = false;
    double angle = 0;
    auto pose = [&] {
        const bool drawn = st.source == 3 && player.isOpen() && player.morph.active(), wire = scope.modelMode() && scope.gen.hasModel();
        const bool on = hold && !rendering && (drawn || wire);
        if (on && !stillWas) {
            Wire w;
            if (wire) scope.gen.likeModel(w);
            const double ahead = (drawn || sound ? player.lead() : 0) * double(player.morph.spin);
            angle = (drawn ? player.morph.turned() : w.turned()) - ahead;
            posed = {};
        }
        stillWas = on;
        if (posing.valid() && posing.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            Still s = posing.get();
            if (on) scope.still(std::move(s.first), s.second);
        }
        if (!on || posing.valid()) return;
        const Pose now{drawn ? static_cast<const void*>(player.morph.path().get()) : model.data(), player.morph.tilt, drawn ? 0 : pitchK, solid};
        if (now == posed) return;
        posed = now;
        if (drawn) {
            auto m = std::make_shared<Morph>();
            m->like(player.morph);
            std::vector<Edge> edges = model;
            if (edges.empty())
                for (const Line& l : tracer.lines())
                    for (size_t i = 1; i < l.size(); i++) edges.push_back({l[i - 1], l[i]});
            posing = std::async(std::launch::async, [m, edges = std::move(edges), rate = player.rate(), beam = player.beamRate(), a = angle] { return Still{stillOf(*m, edges, rate, a), beam}; });
        } else {
            auto w = std::make_shared<Wire>();
            scope.gen.likeModel(*w);
            w->spin = 0;
            w->turn(angle);
            posing = std::async(std::launch::async, [w] { Still s{{}, Generator::rate(Generator::Model)}; w->loop(s.second, s.first); return s; });
        }
    };
    std::vector<Frame> in;
    auto simulate = [&](double dt) {
        figures();
        // Switching the sound on selects the test signal; leaving the test signal switches it off.
        if (sound && !soundWas) st.source = 2;
        if (st.source != 2) sound = false;
        if (sound != soundWas) panel.invalidate();
        soundWas = sound;
        if (!sound && player.testing()) player.close();
        if (st.source != openSource) {
            if (st.source >= 2) audio.close();
            else audio.open(Audio::Source(st.source), target);
            if (openSource == 3) player.close();
            if (st.source == 3 && !player.isOpen() && !files.empty()) playTrack(track);
            openSource = st.source;
        } else if (st.source < 2 && audio.rateChanged(dt)) audio.open(Audio::Source(st.source), target);
        if (sound) {
            player.title = scope.modelMode() ? wireName : panel.cased("TEST SIGNAL");
            if (player.testing() && Generator::rate(player.pattern()) != Generator::rate(st.pattern)) player.close();
            if (!player.testing() && !player.openTest(scope.gen, st.pattern, target)) {
                sound = soundWas = false;
                scope.say(player.error());
                panel.invalidate();
            }
            player.setPattern(st.pattern);
            player.pause(hold);
        }
        if (st.source == 3) {
            player.pause(hold);
            player.setVolume(st.volume);
            if (player.finished()) playTrack(track + 1);  // the list loops
        }
        bool file = st.source == 3 && player.isOpen();
        linked = st.source == 0 && !hold && link.live();
        scope.quiet = linked && link.quiet();
        if (hold) in.clear();
        else if (linked) link.read(dt, in);
        else if (sound) player.read(dt, in);
        else if (st.source == 2) scope.gen.render(st.pattern, dt, in);
        else if (file) player.read(dt, in);
        else if (st.source == 3) in.assign(size_t(dt * 48000), Frame{0, 0});
        else audio.read(dt, in);
        scope.step(in, st.source == 2 ? Generator::rate(st.pattern) : file ? player.beamRate() : st.source == 3 ? 48000 : linked ? link.rate() : audio.rate(), dt);
        pose();
    };

    openFigures(files);
    if (files.empty() && st.source == 3) st.source = 0;
    if (renderOnly) {
        figures();
        Render r;
        r.add(files, st, scope.caption, player.morph);
        std::string text;
        for (bool more = true; more;) {
            more = r.active();
            r.run(1);
            if (r.active() && !r.progress().empty()) fprintf(stderr, "osci: %s\n", r.progress().c_str()), SDL_Delay(1);
            while (r.result(text)) printf("%s\n", text.c_str());
        }
        return r.failed() || files.empty() ? 1 : 0;
    }
    if (st.source == 3) {
        if (!playTrack(0) && !shot.empty()) return 1;
        if (startAt > 0) player.seek(startAt);
    }

    if (!shot.empty()) {
        scope.layout(winW, winH);
        bool live = st.source != 2 || sound;
        const float shutter = .125f;
        int frames = int(shotSeconds * shotFps), shutterFrames = int(std::ceil(shutter * shotFps));
        for (int i = 0; i < frames + shutterFrames; i++) {
            double t = now();
            if (i == frames) scope.crt.startExposure(shutter);
            simulate(1 / shotFps);
            if (live) {
                double left = 1 / shotFps - (now() - t);
                if (left > 0) SDL_DelayPrecise(Uint64(left * 1e9));
            }
        }
        bool file = st.source == 3;
        bool ok = st.source == 2 || file || audio.live();
        int rate = file ? player.beamRate() : st.source != 2 ? audio.rate() : Generator::rate(st.pattern);
        panel.setStatus(panel.cased(file ? "FILE" : st.source == 2 ? "TEST SIGNAL" : ok ? "LIVE" : "NO SIGNAL"), fmt("%.1f kHz", rate / 1e3), ok);
        Offscreen o(winW, winH);
        scope.draw(int(o.fbo), true);
        glFinish();
        if (!writePng(shot, winW, winH, o.fbo)) { fprintf(stderr, "osci: cannot write %s\n", shot.c_str()); return 1; }
        if (file) printf("file position %.2f / %.2f s\n", player.position(), player.duration());
        printf("rate %d  live %d  backing %dx%d\n", rate, ok, scope.crt.width(), scope.crt.height());
        audio.close();
        return 0;
    }

    bool crosshair = false, stripOn = false, renderWas = false, heldBefore = false;
    Strip strip;
    auto previous = [&] { player.position() > 3 ? player.seek(0) : (void)playTrack(track + files.size() - 1); };
    strip.back = previous;
    strip.next = [&] { playTrack(track + 1); };
    strip.toggle = [&] { hold = !hold; };
    strip.seek = [&](double u) { player.seek(player.duration() * u); };
    strip.volume = &st.volume;
    auto overStrip = [&](float x, float y) { return stripOn && scope.overTube(x) && y >= float(scope.ph - Strip::height(scope.ph)); };
    auto stripY = [&](float y) { return y - float(scope.ph - Strip::height(scope.ph)); };
    SDL_Cursor* cross = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_CROSSHAIR);
    std::vector<std::string> dropped;
    double mouseMoved = -10;
    double last = now(), fpsT = last, webDue = 0;
    int webWas = Web::Off, watchedWas = 0, slow = 0, fast = 0;  // frames in a row that the screen held up, or didn't pace at all
    bool unseen = false;
    int fpsN = 0;
    while (running) {
        SDL_Event e;
        if (webAt != webWas) {
            if (std::string error; !web.open(Web::Reach(webAt), error)) webAt = Web::Off, scope.say(error);
            webWas = webAt;
            panel.invalidate();
        }
        if (const int n = web.watching(); n != watchedWas) watchedWas = n, panel.invalidate();
        float den = SDL_GetWindowPixelDensity(win);
        while (scriptAt < script.size() && windowShot.empty() && now() >= scriptDue) {
            std::istringstream s(script[scriptAt++]);
            std::string what, arg;
            s >> what >> std::ws;
            if (what == "drag" || what == "click") {
                float x0, y0, x1, y1;
                s >> x0 >> y0;
                if (!(s >> x1 >> y1)) x1 = x0, y1 = y0;
                for (int i = -1; i <= 11; i++) {
                    const float u = float(std::clamp(i, 0, 10)) / 10, x = x0 + (x1 - x0) * u, y = y0 + (y1 - y0) * u;
                    SDL_zero(e);
                    if (i < 0 || i > 10) e.type = i < 0 ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP, e.button.button = SDL_BUTTON_LEFT, e.button.clicks = 1, e.button.x = x, e.button.y = y;
                    else e.type = SDL_EVENT_MOUSE_MOTION, e.motion.x = x, e.motion.y = y;
                    SDL_PushEvent(&e);
                }
                arg = "0.3";
            } else std::getline(s, arg);
            SDL_zero(e);
            if (what == "key") e.type = SDL_EVENT_KEY_DOWN, e.key.key = SDL_GetKeyFromName(arg.c_str()), SDL_PushEvent(&e);
            else if (what == "type") {
                static std::string text;
                text = arg;
                e.type = SDL_EVENT_TEXT_INPUT, e.text.text = text.c_str(), SDL_PushEvent(&e);
            } else if (what == "shot") windowShot = arg;
            else if (what == "wheel") {
                float x = 0, y = 0, d = 0;
                std::istringstream(arg) >> x >> y >> d;
                scope.wheel(x, y, d, false);
            }
            else if (what == "drop") dropped = {arg}, play(dropped, true);
            else if (what == "quit") running = false;
            scriptDue = now() + (what == "wait" || what == "click" || what == "drag" ? atof(arg.c_str()) : .3);
            break;
        }
        while (SDL_PollEvent(&e)) {
            if (unseen && (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED || e.type == SDL_EVENT_WINDOW_MOUSE_ENTER || e.type == SDL_EVENT_WINDOW_RESTORED))
                unseen = false, SDL_GL_SetSwapInterval(renderWas ? 0 : 1);
            switch (e.type) {
            case SDL_EVENT_QUIT: running = false; break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN: {
                float x = e.button.x * den, y = e.button.y * den;
                if (tracer.on && e.button.button == SDL_BUTTON_RIGHT && scope.overTube(x)) { tracer.finish(); break; }
                if (e.button.button == SDL_BUTTON_RIGHT) scope.down(x, y, 1, true);
                if (e.button.button != SDL_BUTTON_LEFT) break;
                if (overStrip(x, y)) {
                    strip.press(x, stripY(y));
                } else if (tracer.on && scope.overTube(x)) {
                    if (!panel.close()) tracer.press(x, y, e.button.clicks);
                } else if (!scope.down(x, y, e.button.clicks) && e.button.clicks == 2) toggleFull();
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_UP: strip.release(); tracer.release(); scope.up(); break;
            case SDL_EVENT_MOUSE_MOTION:
                mouseMoved = now();
                strip.hover(e.motion.x * den, stripOn ? stripY(e.motion.y * den) : -1);
                if (strip.held()) strip.drag(e.motion.x * den);
                else if (tracer.on && scope.overTube(e.motion.x * den) && (!panel.picking() || tracer.holding())) tracer.move(e.motion.x * den, e.motion.y * den);
                else scope.move(e.motion.x * den, e.motion.y * den, e.motion.yrel * den, SDL_GetModState() & SDL_KMOD_SHIFT);
                break;
            case SDL_EVENT_MOUSE_WHEEL: {
                float d = e.wheel.y != 0 ? e.wheel.y : e.wheel.x;
                if (overStrip(e.wheel.mouse_x * den, e.wheel.mouse_y * den)) strip.wheel(d);
                else scope.wheel(e.wheel.mouse_x * den, e.wheel.mouse_y * den, d, SDL_GetModState() & SDL_KMOD_SHIFT);
                break;
            }
            case SDL_EVENT_DROP_FILE:
                if (e.drop.data) dropped.push_back(e.drop.data);
                break;
            case SDL_EVENT_DROP_COMPLETE:
                if (!dropped.empty()) { play(dropped, true); }
                break;
            case SDL_EVENT_TEXT_INPUT:
                if (panel.typing()) panel.type(e.text.text);
                else if (scope.caption.typing) scope.caption.type(e.text.text);
                break;
            case SDL_EVENT_KEY_DOWN: {
                if (panel.typing()) {
                    const SDL_Keycode key = e.key.key;
                    if (key == SDLK_RETURN || key == SDLK_KP_ENTER) panel.enter();
                    else if (key == SDLK_ESCAPE) panel.close();
                    else if (key == SDLK_BACKSPACE) panel.backspace();
                    else if (key == SDLK_V && (e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI))) {
                        char* clip = SDL_GetClipboardText();
                        panel.type(clip ? clip : "");
                        SDL_free(clip);
                    }
                    break;
                }
                if (scope.caption.typing) {
                    const SDL_Keycode key = e.key.key;
                    const bool enter = key == SDLK_RETURN || key == SDLK_KP_ENTER;
                    if (enter && (e.key.mod & SDL_KMOD_SHIFT)) scope.caption.type("\n");
                    else if (enter || key == SDLK_ESCAPE) scope.caption.typing = false, panel.invalidate();
                    else if (key == SDLK_BACKSPACE && (e.key.mod & SDL_KMOD_CTRL)) scope.caption.set("");
                    else if (key == SDLK_BACKSPACE) scope.caption.backspace();
                    else if (key == SDLK_V && (e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI))) {
                        char* clip = SDL_GetClipboardText();
                        scope.caption.type(clip ? clip : "");
                        SDL_free(clip);
                    }
                    break;
                }
                if (tracer.on) {
                    const SDL_Keycode key = e.key.key;
                    if (key == SDLK_RETURN || key == SDLK_KP_ENTER || key == SDLK_ESCAPE) { tracer.drawing() ? tracer.finish() : void(tracer.on = key != SDLK_ESCAPE); break; }
                    if (key == SDLK_BACKSPACE || (key == SDLK_Z && (e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)))) { tracer.undo(); break; }
                }
                auto bump = [](float& v, float d) { v = std::clamp(v + d, 0.f, 1.f); };
                SDL_Keycode k = e.key.key;
                if (e.key.mod & SDL_KMOD_CTRL) { if (k == SDLK_Q) running = false; else if (k == SDLK_Z && scope.drawMode()) scope.undo(); break; }
                if (scope.gameMode() && (k == SDLK_UP || k == SDLK_DOWN || k == SDLK_W || k == SDLK_S)) break;  // read below
                if (k == SDLK_UP) bump(st.gain, .02f);
                else if (k == SDLK_DOWN) bump(st.gain, -.02f);
                else if (k == SDLK_RIGHT) bump(e.key.mod & SDL_KMOD_SHIFT ? st.bright : st.intensity, .02f);
                else if (k == SDLK_LEFT) bump(e.key.mod & SDL_KMOD_SHIFT ? st.bright : st.intensity, -.02f);
                else if (e.key.repeat) break;
                else if (k == SDLK_TAB) st.panel = !st.panel;
                else if (k == SDLK_F || k == SDLK_F11) toggleFull();
                else if (k == SDLK_ESCAPE) SDL_SetWindowFullscreen(win, false);
                else if (k == SDLK_SPACE) hold = !hold;
                else if (k == SDLK_P) scope.photo();
                else if (k == SDLK_R) scope.recording = !scope.recording;
                else if (k == SDLK_W) st.mode = st.timeMode() ? 0 : 2;
                else if (k == SDLK_V) st.d3 = !st.d3;
                else if (k == SDLK_M) sound = !sound;
                else if (k == SDLK_D) scope.startDraw();
                else if (k == SDLK_Z && scope.drawMode()) scope.undo();
                else if (k == SDLK_E) scope.crt.erase();
                else if (k == SDLK_K) st.store = !st.store;
                else if (k == SDLK_J) st.joins = !st.joins;
                else if (k == SDLK_A) scope.fit();
                else if (k == SDLK_5 + 1) st.tek5103N();
                else if (k == SDLK_G) st.phosphor = (st.phosphor + 1) % kPhosphorCount;
                else if (k == SDLK_T) st.tube = (st.tube + 1) % 3;
                else if (k == SDLK_S) st.source = (st.source + 1) % (files.empty() ? 3 : 4);
                else if (k == SDLK_O) openDialog();
                else if (st.source == 3 && k == SDLK_LEFTBRACKET) player.seek(player.position() - 5);
                else if (st.source == 3 && k == SDLK_RIGHTBRACKET) player.seek(player.position() + 5);
                else if (st.source == 3 && k == SDLK_N && !files.empty()) playTrack(track + 1);
                else if (st.source == 3 && k == SDLK_B && !files.empty()) previous();
                else if (k == SDLK_X) st.invX = !st.invX;
                else if (k == SDLK_Y) st.invY = !st.invY;
                else if (k >= SDLK_1 && k < SDLK_1 + SDL_Keycode(Generator::Count)) { st.source = 2; st.pattern = int(k - SDLK_1); }
                else if (k == SDLK_0) { int src = st.source, pat = st.pattern; bool p = st.panel; Theme ui = st.ui; const float volume = st.volume; st = {}; st.volume = volume; st.ui = ui; st.source = src; st.pattern = pat; st.panel = p; }
                else break;
                panel.invalidate();
                break;
            }
            default:
                if (e.type == evFiles) {
                    auto* v = static_cast<std::vector<std::string>*>(e.user.data1);
                    play(*v);
                    delete v;
                }
            }
        }

        if (const bool keys = scope.caption.typing || panel.typing(); keys != SDL_TextInputActive(win)) keys ? SDL_StartTextInput(win) : SDL_StopTextInput(win);
        if (!fresh) scope.caption.sync();
        int w, h;
        SDL_GetWindowSizeInPixels(win, &w, &h);
        const bool playing = st.source == 3 && player.isOpen();
        scope.foot = playing && st.panel ? Strip::height(h) : 0;
        scope.layout(w, h);
        float mx, my;
        SDL_GetMouseState(&mx, &my);
        if (bool c = (scope.drawMode() || tracer.on) && mx * den < float(scope.pw - scope.panelW); c != crosshair)
            crosshair = c, SDL_SetCursor(c ? cross : SDL_GetDefaultCursor());

        double t = now(), dt = std::clamp(t - last, 1e-4, .1);
        last = t;
        if (!fresh && sync.poll(st)) panel.invalidate();
        if (scope.gameMode() && !hold && !scope.caption.typing && !panel.typing() && SDL_GetKeyboardFocus() == win) {
            const bool* on = SDL_GetKeyboardState(nullptr);
            const int go = (on[SDL_SCANCODE_UP] || on[SDL_SCANCODE_W]) - (on[SDL_SCANCODE_DOWN] || on[SDL_SCANCODE_S]);
            const float edge = Pong::H - Pong::Paddle;
            if (go) scope.gen.paddle = std::clamp(std::clamp(scope.gen.paddle.load(), -edge, edge) + float(go * dt) * 1.9f, -edge, edge);
        }
        if (renderWas && !render.active()) {  // done: what was playing goes on
            renderWas = rendering = unseen = false;
            hold = heldBefore;
            SDL_GL_SetSwapInterval(1);
            panel.invalidate();
        }
        if (rendering && !render.active()) {
            rendering = false;
            if (st.source != 3 || files.empty()) pickRender();
            else film({files[track]});
        } else if (!rendering && render.active()) render.cancel();
        if (!renderWas && render.active()) {
            renderWas = true;
            heldBefore = hold;
            SDL_GL_SetSwapInterval(0);        // the screen would hold it up
            panel.invalidate();
        }
        simulate(dt);
        scope.draw(0, false);
        if (renderWas) {
            hold = true;
            render.run(.05);
            const auto a = scope.tube();
            render.draw(0, a.x, scope.ph - a.y - a.h, a.w, a.h);
        }
        for (std::string s; render.result(s);) scope.say(s), panel.invalidate();
        if (tracer.on) { const auto a = scope.tube(); tracer.draw(panel, 0, scope.ph, a.x, a.y, a.w, a.h); }
        // With the panel hidden the strip only appears while the mouse moves.
        stripOn = st.source == 3 && player.isOpen() && (st.panel || strip.held() || t - mouseMoved < 2);
        if (stripOn) strip.draw(panel, 0, scope.pw - scope.panelW, Strip::height(scope.ph), {!hold, player.position(), player.duration()});
        if (!windowShot.empty()) writePng(windowShot, w, h, 0), windowShot.clear();
        web.frame(t, [&](int fbo) {
            if (renderWas) render.draw(fbo, 0, 0, Web::W, Web::H);
            else scope.crt.draw(fbo, 0, 0, Web::W, Web::H, st.crt(), false);
        });
        const double swap = now();
        SDL_GL_SwapWindow(win);
        // Behind the browser or minimised, a window gets few turns or far too many. Who watches there wants a steady picture.
        slow = now() - swap > .03 ? slow + 1 : 0;
        fast = now() - t < .0015 ? fast + 1 : 0;
        if (const bool alone = webAt != Web::Off && !renderWas && (unseen || slow >= 3 || fast >= 30); alone != unseen && !renderWas) {
            unseen = alone;
            slow = fast = 0;
            SDL_GL_SetSwapInterval(unseen ? 0 : 1);
        }
        if (unseen && !renderWas) {
            webDue = std::max(webDue + 1. / Web::Fps, now());
            if (const double left = webDue - now(); left > 0) SDL_DelayPrecise(Uint64(left * 1e9));
        }

        fpsN++;
        if (t - fpsT >= .5 || scope.message()) {
            static double fps = 0;
            if (t - fpsT >= .5) { fps = fpsN / (t - fpsT); fpsN = 0; fpsT = t; }
            bool test = st.source == 2, file = st.source == 3, ok = test || linked || (file ? player.isOpen() : audio.live());
            std::string a = scope.modelMode() ? scope.gen.hasModel() ? wireName : panel.cased("PICK A 3D MODEL") : test ? panel.cased(!scope.drawMode() ? "TEST SIGNAL" : scope.strokes.empty() ? "DRAW ON THE SCREEN" : "DRAWING") :
                            file ? (ok ? fs::path(files[track]).stem().string() : panel.cased("PRESS O OR DROP A FILE")) : linked ? panel.cased("COPYING ") + link.title() : !audio.error().empty() ? panel.cased(audio.error()) : panel.cased(ok ? "LIVE" : "NO SIGNAL");
            std::string b = fmt("%.1f kHz", (test ? Generator::rate(st.pattern) : file ? player.beamRate() : linked ? link.rate() : audio.rate()) / 1e3) +
                            fmt("   %.0f fps", fps);
            if (auto* msg = scope.message()) b = *msg;
            if (renderWas && !render.progress().empty()) b = render.progress(), panel.invalidate();
            panel.setStatus(hold ? panel.cased(file ? "PAUSED" : "HOLD") : a, b, ok);
        }
    }
    scope.caption.typing = false;
    if (!fresh) sync.save(st, true), scope.caption.sync();
    scope.stopRecording();
    render.cancel();
    web.close();
    audio.close();
    SDL_GL_DestroyContext(gl);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
