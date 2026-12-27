#include "web.h"
#include "crt.h"
#include "gl.h"
#include "jpeg.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using Socket = SOCKET;
static int waitFor(WSAPOLLFD* p, size_t n, int ms) { return WSAPoll(p, ULONG(n), ms); }
static void shut(intptr_t s) { closesocket(Socket(s)); }
static bool later() { return WSAGetLastError() == WSAEWOULDBLOCK; }
using Poll = WSAPOLLFD;
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
using Socket = int;
static int waitFor(pollfd* p, size_t n, int ms) { return poll(p, nfds_t(n), ms); }
static void shut(intptr_t s) { ::close(Socket(s)); }
static bool later() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
using Poll = pollfd;
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static constexpr int Port = 5103;          // as in Tektronix 5103N; the next ones if it is taken
static constexpr size_t Bytes = size_t(Web::W) * Web::H * 3 / 2;

// The picture stands on its own in the middle. Whatever arrives is shown at once, and what comes too fast is left out.
static const char kPage[] = R"(<!doctype html><html lang="en"><meta charset="utf-8"><title>osci</title>
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover"><link rel="icon" href="data:,">
<style>
html,body{margin:0;height:100%;background:#070808;overflow:hidden}
canvas{position:fixed;inset:0;margin:auto;width:min(100vw,125vh);width:min(100dvw,125dvh);aspect-ratio:5/4;transition:opacity .4s}
p{position:fixed;inset:0;margin:auto;height:1.5em;text-align:center;color:#9aa4ad;font:16px Nunito,system-ui,sans-serif;pointer-events:none}
.off canvas{opacity:.15}body:not(.off) p{display:none}
</style><body class="off"><canvas width="1280" height="1024"></canvas><p>connecting</p><script>
const c=document.querySelector('canvas'),g=c.getContext('2d',{alpha:false}),p=document.querySelector('p'),b=document.body;
let stop=null,next=null,busy=false;
async function show(){
  if(busy)return;
  busy=true;
  while(next){const j=next;next=null;
    try{const i=await createImageBitmap(new Blob([j],{type:'image/jpeg'}));g.drawImage(i,0,0);i.close();b.className=''}catch{}
  }
  busy=false;
}
async function watch(){
  if(stop||document.hidden)return;
  const mine=stop=new AbortController;
  let why='osci is closed, or its browser view is off';
  try{
    const r=await fetch('/live',{signal:mine.signal,cache:'no-store'});
    if(!r.ok)why=await r.text();
    else for(let from=r.body.getReader(),buf=new Uint8Array(1<<20),n=0;;){
      const{done,value:v}=await from.read();
      if(done)break;
      if(n+v.length>buf.length){const m=new Uint8Array((n+v.length)*2);m.set(buf.subarray(0,n));buf=m}
      buf.set(v,n);n+=v.length;
      let at=0;
      for(const d=new DataView(buf.buffer);n-at>=4;){
        const size=d.getUint32(at);
        if(n-at-4<size)break;
        next=buf.slice(at+4,at+4+size);at+=4+size;
      }
      if(at){buf.copyWithin(0,at,n);n-=at;show()}
    }
  }catch{}
  if(stop===mine)stop=null;
  if(!mine.signal.aborted){p.textContent=why;b.className='off';setTimeout(watch,1000)}
}
document.onvisibilitychange=()=>{if(document.hidden){stop?.abort();stop=null}else watch()};
c.ondblclick=()=>document.fullscreenElement?document.exitFullscreen():b.requestFullscreen?.();
watch();
</script></body></html>)";

static double clockNow() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// --- who may look

static bool atHome(uint32_t ip) {          // private addresses, and this computer
    return ip >> 24 == 127 || ip >> 24 == 10 || ip >> 20 == 0xAC1 || ip >> 16 == 0xC0A8 || ip >> 16 == 0xA9FE;
}

// Websites can point their own names at this computer to get at what it serves. They can't do that with a plain address.
static bool plainHost(std::string h) {
    h = h.substr(0, h.find(':'));
    for (char& c : h) c = char(tolower(static_cast<unsigned char>(c)));
    in_addr a;
    return h == "localhost" || (h.size() > 6 && h.compare(h.size() - 6, 6, ".local") == 0) || inet_pton(AF_INET, h.c_str(), &a) == 1;
}

// This computer's address in its network. Connecting this kind of socket sends nothing, it only looks up the way.
static std::string ownAddress() {
    std::string found;
    const auto text = [](in_addr a) { char b[INET_ADDRSTRLEN] = ""; inet_ntop(AF_INET, &a, b, sizeof b); return std::string(b); };
    if (const Socket s = socket(AF_INET, SOCK_DGRAM, 0); intptr_t(s) != -1) {
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_port = htons(9);
        inet_pton(AF_INET, "192.0.2.1", &to.sin_addr);  // reserved, belongs to nobody
        sockaddr_in me{};
        socklen_t n = sizeof me;
        if (connect(s, reinterpret_cast<sockaddr*>(&to), sizeof to) == 0 && getsockname(s, reinterpret_cast<sockaddr*>(&me), &n) == 0 && atHome(ntohl(me.sin_addr.s_addr)))
            found = text(me.sin_addr);
        shut(intptr_t(s));
    }
#ifndef _WIN32
    // That may lead into a VPN, where nobody at home would find it.
    ifaddrs* all = nullptr;
    if (getifaddrs(&all) != 0) return found;
    std::string best;
    for (ifaddrs* i = all; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_UP) || !(i->ifa_flags & IFF_BROADCAST) || (i->ifa_flags & IFF_POINTOPOINT)) continue;
        const std::string name = i->ifa_name;
        bool made = false;                 // for containers and virtual machines
        for (const char* v : {"docker", "br-", "virbr", "veth", "podman", "cni", "vmnet", "vboxnet", "bridge", "waydroid", "lxc"}) made |= name.rfind(v, 0) == 0;
        sockaddr_in a;
        memcpy(&a, i->ifa_addr, sizeof a);
        if (made || !atHome(ntohl(a.sin_addr.s_addr))) continue;
        if (const std::string t = text(a.sin_addr); best.empty() || t == found) best = t;
    }
    freeifaddrs(all);
    if (!best.empty()) return best;
#endif
    return found;
}

// --- the server

struct Web::Guest {
    intptr_t s;
    uint32_t ip;
    double since;                          // the last sign of life
    std::string asked;
    std::vector<uint8_t> out;
    size_t sent = 0;
    bool live = false, answered = false;
    uint64_t seen = 0;
};

static void nonBlocking(Socket s) {
#ifdef _WIN32
    u_long yes = 1;
    ioctlsocket(s, long(FIONBIO), &yes);
    SetHandleInformation(HANDLE(s), HANDLE_FLAG_INHERIT, 0);
#else
    fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
    fcntl(s, F_SETFD, FD_CLOEXEC);         // ffmpeg must not hold it open
#endif
#ifdef SO_NOSIGPIPE
    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
}

template <class T> static void option(Socket s, int level, int name, T v) { setsockopt(s, level, name, reinterpret_cast<const char*>(&v), sizeof v); }

bool Web::open(Reach reach, std::string& error) {
    if (reach == reach_) return true;
    close();
    if (reach == Off) return true;
#ifdef _WIN32
    static const bool started = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }();
    if (!started) { error = "no network"; return false; }
#endif
    host_ = reach == Home ? ownAddress() : "localhost";
    if (host_.empty()) { error = "not connected to a home network"; return false; }
    for (port_ = Port; port_ < Port + 10; port_++) {
        const Socket s = socket(AF_INET, SOCK_STREAM, 0);
        if (intptr_t(s) == -1) break;
        nonBlocking(s);
#ifdef _WIN32
        option(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1);
#else
        option(s, SOL_SOCKET, SO_REUSEADDR, 1);
#endif
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(uint16_t(port_));
        a.sin_addr.s_addr = htonl(reach == Home ? INADDR_ANY : INADDR_LOOPBACK);
        if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0 && listen(s, 8) == 0) { door_ = intptr_t(s); break; }
        shut(intptr_t(s));
    }
    if (door_ == -1) { error = "can't open the browser view"; return false; }
    reach_ = reach;
    quit_ = false;
    fresh_ = false;
    filled_[0] = filled_[1] = false;
    server_ = std::thread([this] { serve(); });
    return true;
}

void Web::close() {
    if (reach_ == Off) return;
    quit_ = true;
    server_.join();
    shut(door_);
    door_ = -1;
    reach_ = Off;
    watching_ = 0;
    hungry_ = false;
}

std::string Web::address() const { return reach_ == Off ? "" : "http://" + host_ + ":" + std::to_string(port_); }

// A request has come in whole.
void Web::answer(Guest& g) {
    const std::string& q = g.asked;
    const auto header = [&](const char* name) {
        for (size_t at = q.find("\r\n"); at != std::string::npos && at + 2 < q.size(); at = q.find("\r\n", at + 2)) {
            size_t i = at + 2, k = 0;
            while (name[k] && i < q.size() && tolower(static_cast<unsigned char>(q[i])) == name[k]) i++, k++;
            if (name[k] || i >= q.size() || q[i] != ':') continue;
            for (i++; i < q.size() && q[i] == ' ';) i++;
            return q.substr(i, q.find("\r\n", i) - i);
        }
        return std::string();
    };
    const size_t space = q.find(' ');
    const std::string path = q.substr(space + 1, q.find_first_of(" ?", space + 1) - space - 1);
    std::string status = "200 OK", type = "text/html; charset=utf-8", body;
    if (q.compare(0, 4, "GET ") != 0) status = "405 Method Not Allowed", body = "osci only shows";
    else if (!plainHost(header("host")) || (path == "/live" && header("sec-fetch-site") == "cross-site")) status = "403 Forbidden", body = "not from here";
    else if (path == "/") body = kPage;
    else if (path != "/live") status = "404 Not Found", body = "nothing here";
    else if (watching_ >= 8) status = "503 Service Unavailable", body = "too many are watching already";
    else g.live = true, type = "application/octet-stream";
    if (status[0] != '2') type = "text/plain";
    std::string head = "HTTP/1.1 " + status + "\r\nContent-Type: " + type + "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
                       "Cross-Origin-Resource-Policy: same-origin\r\nX-Frame-Options: DENY\r\nConnection: close\r\n";
    if (!g.live) head += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    head += "\r\n" + body;
    g.out.assign(head.begin(), head.end());
    g.answered = true;
    if (g.live) watching_++;
}

void Web::serve() {
    std::vector<Guest> guests;
    std::vector<Poll> polls;
    std::vector<uint8_t> raw, picture;
    uint64_t number = 0;
    const auto drop = [&](size_t i) {
        shut(guests[i].s);
        if (guests[i].live) watching_--;
        guests.erase(guests.begin() + long(i));
    };
    while (!quit_) {
        polls.assign(1, Poll{});
        polls[0].fd = Socket(door_);
        polls[0].events = POLLIN;
        for (const Guest& g : guests) {
            Poll p{};
            p.fd = Socket(g.s);
            p.events = short(POLLIN | (g.sent < g.out.size() ? POLLOUT : 0));
            polls.push_back(p);
        }
        waitFor(polls.data(), polls.size(), watching_ ? 3 : 50);
        const double now = clockNow();

        for (size_t i = guests.size(); i-- > 0;) {
            Guest& g = guests[i];
            const short got = polls[i + 1].revents;
            bool gone = false;
            if (got & (POLLIN | POLLHUP | POLLERR | POLLNVAL)) {
                char b[2048];
                const auto n = recv(Socket(g.s), b, sizeof b, 0);
                if (n > 0) {
                    if (!g.answered) {
                        g.asked.append(b, size_t(n));
                        if (g.asked.find("\r\n\r\n") != std::string::npos) answer(g), g.since = now, g.seen = number;
                        else gone = g.asked.size() > 16384;
                    }
                } else gone = n == 0 || !later();
            }
            // One that has gone to sleep, or never asks.
            if (gone || (now - g.since > (g.live ? 15 : 5) && !(g.live && g.sent == g.out.size()))) drop(i);
        }

        if (polls[0].revents & POLLIN) {
            sockaddr_in a{};
            socklen_t n = sizeof a;
            const Socket s = accept(Socket(door_), reinterpret_cast<sockaddr*>(&a), &n);
            if (intptr_t(s) != -1) {
                const uint32_t ip = ntohl(a.sin_addr.s_addr);
                if (guests.size() >= 24 || !atHome(ip)) shut(intptr_t(s));
                else {
                    nonBlocking(s);
                    option(s, IPPROTO_TCP, TCP_NODELAY, 1);
                    option(s, SOL_SOCKET, SO_SNDBUF, 256 * 1024);  // what waits here is late already
                    guests.push_back({intptr_t(s), ip, now, {}, {}});
                }
            }
        }

        bool work = false;
        {
            std::lock_guard g(lock_);
            if (fresh_) raw.swap(raw_), fresh_ = false, work = true;
        }
        if (work && watching_) {
            picture.assign(4, 0);
            jpeg(raw.data(), W, H, 88, picture);
            const uint32_t n = uint32_t(picture.size() - 4);
            for (int i = 0; i < 4; i++) picture[size_t(i)] = uint8_t(n >> (24 - 8 * i));
            number++;
        }
        bool hungry = false;
        for (size_t i = guests.size(); i-- > 0;) {
            Guest& g = guests[i];
            if (!g.answered) continue;
            // Each gets the newest picture once the one before has left, however slow the way is.
            if (g.live && g.sent == g.out.size() && g.seen != number) g.out = picture, g.sent = 0, g.seen = number, g.since = now;
            if (g.sent < g.out.size()) {
                const auto n = send(Socket(g.s), reinterpret_cast<const char*>(g.out.data() + g.sent), int(g.out.size() - g.sent), MSG_NOSIGNAL);
                if (n > 0) g.sent += size_t(n), g.since = now;
                else if (n < 0 && !later()) { drop(i); continue; }
            }
            if (g.sent == g.out.size()) {
                if (g.live) hungry = true;
                else {                     // said it all; the guest hangs up
#ifdef _WIN32
                    shutdown(Socket(g.s), SD_SEND);
#else
                    shutdown(Socket(g.s), SHUT_WR);
#endif
                }
            }
        }
        hungry_ = hungry;
    }
    for (const Guest& g : guests) shut(g.s);
}

// --- the pictures

// As in the recorder, but in the colours of JPEG: full range, BT.601.
static const char* kYuvFs = R"(#version 410 core
uniform sampler2D t; uniform ivec2 size; out vec4 o;
vec3 at(int x, int y){ return texelFetch(t, ivec2(clamp(x,0,size.x-1), size.y-1-y), 0).rgb; }
void main(){
  ivec2 p = ivec2(gl_FragCoord.xy);
  const vec3 k = vec3(.299,.587,.114);
  if (p.y < size.y) { o = vec4(dot(at(p.x,p.y), k)); return; }
  int x = p.x & ~1, y = (p.y-size.y)*2;
  vec3 c = (at(x,y) + at(x+1,y) + at(x,y+1) + at(x+1,y+1))/4.;
  float l = dot(c, k);
  o = vec4(128./255. + ((p.x&1)==0 ? (c.b-l)/1.772 : (c.r-l)/1.402));
}
)";

void Web::prepare() {
    const auto target = [](unsigned& fbo, unsigned& tex, GLenum format, int h) {
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        texStorage(format, W, h);
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    };
    target(fbo_, tex_, GL_RGBA8, H);
    target(yuvFbo_, yuv_, GL_R8, H * 3 / 2);
    toYuv_ = buildProgram(kFullscreenVs, kYuvFs);
    glGenVertexArrays(1, &vao_);
    glGenBuffers(2, pbo_);
    for (unsigned b : pbo_) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, b);
        glBufferData(GL_PIXEL_PACK_BUFFER, GLsizeiptr(Bytes), nullptr, GL_STREAM_READ);
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
}

void Web::frame(double now, const std::function<void(int)>& draw) {
    if (reach_ == Off || !watching_ || now < due_ - .25 / Fps) return;
    due_ = std::max(due_ + 1. / Fps, now - .5 / Fps);
    // The one before has been copied by now, so the picture on the screen never waits.
    if (const int old = slot_ ^ 1; filled_[old]) {
        filled_[old] = false;
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo_[old]);
        if (const void* p = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, GLsizeiptr(Bytes), GL_MAP_READ_BIT)) {
            std::lock_guard g(lock_);
            raw_.resize(Bytes);
            memcpy(raw_.data(), p, Bytes);
            fresh_ = true;
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    }
    if (!hungry_) return;                  // the way to them is still full
    if (!fbo_) prepare();
    draw(int(fbo_));
    glBindFramebuffer(GL_FRAMEBUFFER, yuvFbo_);
    glViewport(0, 0, W, H * 3 / 2);
    glDisable(GL_BLEND);
    glUseProgram(toYuv_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_);
    glUniform1i(glGetUniformLocation(toYuv_, "t"), 0);
    glUniform2i(glGetUniformLocation(toYuv_, "size"), W, H);
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo_[slot_]);
    glReadPixels(0, 0, W, H * 3 / 2, GL_RED, GL_UNSIGNED_BYTE, nullptr);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    filled_[slot_] = true;
    slot_ ^= 1;
}
